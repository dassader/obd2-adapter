#include "driver.hpp"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_err.h"
#include "lin_core/frame.hpp"
#include "pulse.hpp"
#include "soc/clk_tree_defs.h"
#include "soc/soc_caps.h"

#include <driver/rmt_common.h>
#include <span>

namespace obd2::lin::rmt {
bool Driver::start_transmitter() {
    auto& state = tx_state_;
    rmt_tx_channel_config_t config{};
    config.gpio_num = tx_;
    config.clk_src = RMT_CLK_SRC_DEFAULT;
    config.resolution_hz = pulse_clock(baud_);
    config.mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL;
    config.trans_queue_depth = 1;
    config.flags.init_level = 1;
    const rmt_copy_encoder_config_t kCopy{};
    if (rmt_new_tx_channel(&config, &state.channel) != ESP_OK ||
        rmt_new_copy_encoder(&kCopy, &state.encoder) != ESP_OK) {
        return false;
    }
    state.enabled = rmt_enable(state.channel) == ESP_OK;
    return state.enabled;
}
void Driver::stop_transmitter() {
    auto& state = tx_state_;
    if (state.enabled) {
        static_cast<void>(rmt_disable(state.channel));
    }
    if (state.channel != nullptr) {
        static_cast<void>(rmt_del_channel(state.channel));
    }
    if (state.encoder != nullptr) {
        static_cast<void>(rmt_del_encoder(state.encoder));
    }
    state = {};
}
bool Driver::transmit(const Frame& frame, unsigned baud, bool header) {
    auto& state = tx_state_;
    const auto kCount =
        encode(state.symbols, frame, {.clock = pulse_clock(baud_), .baud = baud}, header);
    const auto kBytes = std::span{state.symbols}.first(kCount).size_bytes();
    rmt_transmit_config_t config{};
    config.flags.eot_level = 1;
    if (rmt_transmit(state.channel, state.encoder, state.symbols.data(), kBytes, &config) !=
        ESP_OK) {
        return false;
    }
    constexpr int kMaxWaitMs = 250;
    if (rmt_tx_wait_all_done(state.channel, kMaxWaitMs) == ESP_OK) {
        return true;
    }
    static_cast<void>(rmt_disable(state.channel));
    state.enabled = rmt_enable(state.channel) == ESP_OK;
    return false;
}
}
