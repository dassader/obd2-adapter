
#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "can_twai/lifecycle.hpp"
#include "esp_clk_tree.h"
#include "esp_err.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "esp_twai_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/twai_types.h"
#include "soc/clk_tree_defs.h"
#include "soc/gpio_num.h"
#include "twai_bus_internal.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <optional>
namespace obd2::can::twai_detail {
BusResult result(esp_err_t error) {
    switch (error) {
    case ESP_OK:
        return BusResult::kOk;
    case ESP_ERR_TIMEOUT:
        return BusResult::kTimeout;
    case ESP_ERR_INVALID_ARG:
        return BusResult::kInvalid;
    default:
        return BusResult::kFailure;
    }
}

std::uint32_t TwaiBus::clock_hz() const {
    std::uint32_t frequency = 0;
    if (esp_clk_tree_src_get_freq_hz(SOC_MOD_CLK_XTAL, ESP_CLK_TREE_SRC_FREQ_PRECISION_EXACT,
                                     &frequency) != ESP_OK) {
        return 0;
    }
    return frequency;
}

bool TwaiBus::allocate_queues() {
    if (received_ == nullptr) {
        received_ = xQueueCreate(kReceiveQueueDepth, sizeof(Frame));
    }
    if (completed_ == nullptr) {
        completed_ = xQueueCreate(1, sizeof(TransmitCompletion));
    }
    return received_ != nullptr && completed_ != nullptr;
}

BusResult TwaiBus::create_node(const BusOptions& options) {
    twai_onchip_node_config_t config{};
    config.io_cfg.tx = static_cast<gpio_num_t>(pins_.tx);
    config.io_cfg.rx = static_cast<gpio_num_t>(pins_.rx);
    config.io_cfg.quanta_clk_out = GPIO_NUM_NC;
    config.io_cfg.bus_off_indicator = GPIO_NUM_NC;
    config.clk_src = TWAI_CLK_SRC_XTAL;

    config.bit_timing.bitrate = kInitialBitrate;
    config.tx_queue_depth = 1;

    constexpr std::uint32_t kTimestampHz = 1000000;
    config.timestamp_resolution_hz = kTimestampHz;
    // A received frame does not prove that the transmit path works.
    // Bound each submission in hardware, before the first error ISR runs.
    config.fail_retry_cnt = 0;
    config.flags.enable_listen_only = options.listen_only;
    if (const auto kError = twai_new_node_onchip(&config, &node_); kError != ESP_OK) {
        static_cast<void>(idle_tx());
        return result(kError);
    }
    const auto kConfigured = configure_node(options);
    if (kConfigured != BusResult::kOk) {
        static_cast<void>(close());
    }
    return kConfigured;
}
BusResult TwaiBus::configure_node(const BusOptions& options) {
    const twai_event_callbacks_t kCallbacks{.on_tx_done = on_tx,
                                            .on_rx_done = on_rx,
                                            .on_state_change = on_state,
                                            .on_error = on_error};
    auto error = twai_node_register_event_callbacks(node_, &kCallbacks, this);
    const twai_timing_advanced_config_t kTiming{.brp = options.timing.brp,
                                                .prop_seg = 0,
                                                .tseg_1 = options.timing.segment1,
                                                .tseg_2 = options.timing.segment2,
                                                .sjw = options.timing.sjw,
                                                .ssp_offset = 0};
    if (error == ESP_OK) {
        error = twai_node_reconfig_timing(node_, &kTiming, nullptr);
    }

    const auto kPlan = plan_hardware_filter(options);
    acceptance_pattern_ = options.acceptance ? options.acceptance->pattern : 0;
    acceptance_mask_ = options.acceptance ? options.acceptance->mask : 0;
    acceptance_isr_enabled_ = kPlan.isr_acceptance_enabled;
    receive_id_width_ = options.receive_id_width;

    twai_mask_filter_config_t filter{};
    std::memset(&filter, 0, sizeof(filter));

    filter.id = kPlan.id;
    filter.mask = kPlan.mask;
    filter.is_ext = kPlan.extended ? 1U : 0U;
    if (error == ESP_OK) {
        error = twai_node_config_mask_filter(node_, 0, &filter);
    }
    return result(error);
}

BusResult TwaiBus::open(const BusOptions& options) {
    if (node_ != nullptr || close_failed_ || !valid_timing(options.timing) ||
        options.timing.clock_hz != clock_hz() || pins_.tx < 0 || pins_.rx < 0 ||
        pins_.tx == pins_.rx || (options.acceptance && !valid_acceptance(*options.acceptance))) {
        return BusResult::kInvalid;
    }
    if (!allocate_queues()) {
        return BusResult::kFailure;
    }

    const auto kCreated = create_node(options);
    if (kCreated != BusResult::kOk) {
        return kCreated;
    }
    const auto kResult = result(twai_node_enable(node_));
    enabled_ = kResult == BusResult::kOk;
    close_failed_ = false;
    if (enabled_) {
        retained_status_.reset();
    } else {
        static_cast<void>(close());
    }
    return kResult;
}

BusResult TwaiBus::close() {
    retained_status_.reset();
    if (node_ == nullptr) {
        close_failed_ = false;
        return BusResult::kOk;
    }
    if (enabled_ || close_failed_) {

        const auto kError = twai_node_disable(node_);
        if (kError != ESP_OK && kError != ESP_ERR_INVALID_STATE) {
            close_failed_ = true;
            return result(kError);
        }
        enabled_ = false;
    }

    if (!synchronize_twai_deferred_callbacks()) {
        close_failed_ = true;
        return BusResult::kFailure;
    }
    const auto kResult = result(twai_node_delete(node_));
    if (kResult == BusResult::kOk) {
        reset_closed_node();
        static_cast<void>(idle_tx());
    } else {
        close_failed_ = true;
    }
    return kResult;
}

void TwaiBus::reset_closed_node() {
    node_ = nullptr;
    enabled_ = false;
    close_failed_ = false;
    recovering_ = false;
    last_completed_us_ = 0;
    receive_fault_ = false;
    lost_frames_ = 0;
    tx_busy_ = false;
    tx_fault_ = false;
    tx_attempted_ = false;
    tx_window_.reset();
    acceptance_isr_enabled_ = false;
    acceptance_pattern_ = 0;
    acceptance_mask_ = 0;
    receive_id_width_ = can::ReceiveIdWidth::kBoth;
    discard_received();
    if (completed_ != nullptr) {
        xQueueReset(completed_);
    }
}
}
