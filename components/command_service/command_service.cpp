#include "command_service/command_service.hpp"

#include "app_settings.hpp"
#include "bus_commands.hpp"
#include "bus_manager/manager.hpp"
#include "can2_session.hpp"
#include "can_core/bus.hpp"
#include "can_runtime/runtime.hpp"
#include "cmd_core/command.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/session.hpp"
#include "command_stream.hpp"
#include "command_transport.hpp"
#include "config_nvs/nvs_store.hpp"
#include "config_nvs/protocol_store.hpp"
#include "device_clock.hpp"
#include "esp_err.h"
#include "esp_log_color.h"
#include "esp_log_format.h"
#include "esp_log_level.h"
#include "esp_log_timestamp.h"
#include "esp_log_write.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "identity_settings.hpp"
#include "ota_commands.hpp"
#include "tp_service.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2 {
namespace {
constexpr auto* kTag = "commands";
constexpr UBaseType_t kInputQueueDepth = 8;
constexpr std::uint32_t kWorkerStackSize = 8192;
constexpr UBaseType_t kWorkerPriority = 4;
constexpr std::uint32_t kBusPollIntervalMs = 10;

class CommandService {
  public:
    static CommandService& instance() {
        static CommandService service;
        return service;
    }
    CommandService(const CommandService&) = delete;
    CommandService& operator=(const CommandService&) = delete;
    CommandService(CommandService&&) = delete;
    CommandService& operator=(CommandService&&) = delete;
    ~CommandService() = default;

    esp_err_t start(bus::Manager& manager, const cmd::PeriodicPolicy* periodic_policy) {
        if (input_ != nullptr || !kExtensions.valid()) {
            return ESP_ERR_INVALID_STATE;
        }
        if (const auto kError = clock_.initialize(); kError != ESP_OK) {
            return kError;
        }
        manager_ = &manager;
        if (const auto kError = attach_bus(manager.primary()); kError != ESP_OK) {
            return kError;
        }
        configure_interpreter(periodic_policy);
        if (const auto kError = initialize_worker(); kError != ESP_OK) {
            return kError;
        }
        if (const auto kError =
                initialize_can2_session([] { return instance().manager_->parallel(); });
            kError != ESP_OK) {
            return kError;
        }
        return transport_.start(on_bytes);
    }

  private:
    CommandService() = default;

    esp_err_t attach_bus(can::Bus& bus) {
        if (const auto kError = can::start_runtime(bus); kError != ESP_OK) {
            return kError;
        }
        auto& legacy = can::legacy_port();
        bus_ = &legacy;
        ota_.attach(legacy, *manager_);
        session_.attach_stream_handler(stream_command);
        interpreter_.attach_bus(legacy);
        interpreter_.attach_clock(clock_);
        interpreter_.attach_waiter(clock_);
        if (const auto kError = start_tp_service(can::tp_port(), clock_); kError != ESP_OK) {
            return kError;
        }
        return ESP_OK;
    }
    static std::optional<cmd::Execution> management(const cmd::Command& command,
                                                    cmd::Replies& replies) {
        auto& service = instance();
        if (command.canonical().starts_with("AT+APPS")) {
            return app_settings(command.canonical(), replies);
        }
        if (command.canonical().starts_with("AT+ID")) {
            return identity_settings(command.canonical(), service.storage_, replies);
        }
        return bus_command(*service.manager_,
                           {service.epoch_, [] { return instance().transport_.session(); }},
                           command, replies);
    }
    void configure_interpreter(const cmd::PeriodicPolicy* periodic_policy) {
        interpreter_.attach_extensions(kExtensions);
        interpreter_.attach_management(management);
        interpreter_.attach_storage(storage_);
        interpreter_.attach_user_byte_storage(storage_);
        interpreter_.attach_identity_storage(storage_);
        interpreter_.attach_protocol_storage(protocol_storage_);
        if (interpreter_.load_saved_protocol()) {
            esp_log_write(ESP_LOG_INFO, kTag, LOG_FORMAT(I, "Restored saved OBD protocol"),
                          esp_log_timestamp(), kTag);
        }
        periodic_.attach(interpreter_.state(), interpreter_.periodic_messages(), *bus_, clock_);
        if (periodic_policy != nullptr) {
            periodic_.set_policy(*periodic_policy);
        }
        interpreter_.attach_periodic(periodic_);
    }
    esp_err_t initialize_worker() {
        input_ = xQueueCreate(kInputQueueDepth, sizeof(InputPacket));
        if (input_ == nullptr) {
            return ESP_ERR_NO_MEM;
        }
        const esp_timer_create_args_t kArgs{.callback = wake_periodic,
                                            .arg = this,
                                            .dispatch_method = ESP_TIMER_TASK,
                                            .name = "cmd_periodic",
                                            .skip_unhandled_events = false};
        if (const auto kError = esp_timer_create(&kArgs, &periodic_timer_); kError != ESP_OK) {
            vQueueDelete(input_);
            input_ = nullptr;
            return kError;
        }
        if (xTaskCreate(worker, "cmd_worker", kWorkerStackSize, this, kWorkerPriority, nullptr) !=
            pdPASS) {
            static_cast<void>(esp_timer_delete(periodic_timer_));
            periodic_timer_ = nullptr;
            vQueueDelete(input_);
            input_ = nullptr;
            return ESP_ERR_NO_MEM;
        }
        return ESP_OK;
    }
    static std::optional<bool> stream_command(std::string_view command, cmd::Input& input,
                                              cmd::Output& output) {
        return instance().ota_.execute(command, input, output);
    }

    static bool on_bytes(std::span<const char> bytes) {
        auto& service = instance();
        if (service.kExtensions.consume_input(bytes)) {
            return true;
        }
        if (bytes.size() > kPacketCapacity) {
            return false;
        }
        InputPacket packet{.length = bytes.size(), .session = service.transport_.session()};
        std::ranges::copy(bytes, packet.bytes.begin());
        return xQueueSend(service.input_, &packet,
                          pdMS_TO_TICKS(service.transport_.input_queue_wait_ms())) == pdTRUE;
    }

    static void worker(void* argument) {
        static_cast<CommandService*>(argument)->run();
    }

    static void wake_periodic(void* argument) {
        auto& service = *static_cast<CommandService*>(argument);
        const InputPacket kWake{.kind = InputKind::kPeriodicWake};

        static_cast<void>(xQueueSend(service.input_, &kWake, 0));
    }

    void arm_periodic(std::size_t sent) {
        static_cast<void>(esp_timer_stop(periodic_timer_));
        const auto kDeadline = periodic_.next_deadline_us(false);
        const auto kNow = clock_.now_us();
        constexpr std::uint64_t kHorizonUs = std::uint64_t{kBusPollIntervalMs} * 1000;
        if (kDeadline && (*kDeadline > kNow || sent != 0)) {
            const auto kDelay = *kDeadline > kNow ? *kDeadline - kNow : 1;
            if (kDelay <= kHorizonUs) {
                static_cast<void>(esp_timer_start_once(periodic_timer_, kDelay));
            }
        }
    }

    void service_idle(std::uint32_t& epoch) {
        if (epoch != 0 && epoch != transport_.session()) {
            detach_host(epoch);
            epoch = 0;
        }
        if (!kExtensions.owns_bus()) {
            bus_->poll();
            arm_periodic(periodic_.poll_idle());
        }
        if (epoch != 0) {
            CommandOutput timeout_output{transport_, epoch};
            static_cast<void>(session_.poll_input_timeout(timeout_output) &&
                              timeout_output.flush());
        }
    }
    void detach_host(std::uint32_t epoch) {
        if (epoch != 0) {
            manager_->detach();
            kExtensions.detach();
        }
        if (epoch != 0 && interpreter_.periodic_messages().empty() && bus_->is_open()) {
            static_cast<void>(bus_->close());
        }
        ota_.detach();
        session_.reset_input();
    }
    void process_packet(const InputPacket& packet, std::uint32_t& epoch) {
        if (epoch != packet.session) {
            detach_host(epoch);
            epoch = packet.session;
            epoch_ = epoch;
        }
        if (ota_.quarantined()) {
            return;
        }
        CommandInput input{input_, packet, transport_};
        CommandOutput output{transport_, epoch};
        const bool kDelivered = session_.receive(input, output) && output.flush();
        if (!kDelivered) {
            if (!ota_.quarantined()) {
                ota_.detach();
            }
            session_.reset_input();
            esp_log_write(ESP_LOG_WARN, kTag, LOG_FORMAT(W, "Command transport interrupted"),
                          esp_log_timestamp(), kTag);
        }
    }
    void run() {
        InputPacket packet{};
        std::uint32_t epoch = 0;
        for (;;) {
            service_idle(epoch);
            const auto kReceived =
                xQueueReceive(input_, &packet, pdMS_TO_TICKS(kBusPollIntervalMs));
            static_cast<void>(esp_timer_stop(periodic_timer_));
            if (kReceived == pdTRUE && packet.kind == InputKind::kBytes &&
                packet.session == transport_.session()) {
                process_packet(packet, epoch);
            }
        }
    }

    CommandTransport& transport_{selected_command_transport()};
    const std::array<cmd::CommandExtension*, 1> kExtensionPorts{&tp_service()};
    const cmd::CommandExtensions kExtensions{kExtensionPorts};
    DeviceClock clock_;
    bus::Manager* manager_{};
    std::uint32_t epoch_{};
    can::Bus* bus_{nullptr};
    config::NvsStore storage_;
    config::NvsProtocolStore protocol_storage_;
    cmd::Interpreter interpreter_;
    OtaCommands ota_{interpreter_.state(), kExtensions};
    cmd::PeriodicService periodic_;
    cmd::Session session_{interpreter_, kExtensions, clock_};
    QueueHandle_t input_{nullptr};
    esp_timer_handle_t periodic_timer_{nullptr};
};
}

esp_err_t start_command_service(bus::Manager& manager, const cmd::PeriodicPolicy* periodic_policy) {
    return CommandService::instance().start(manager, periodic_policy);
}

}
