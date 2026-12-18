#include "cmd_core/command_extension.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/mixed_policy.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/state.hpp"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tp20_core/codec.hpp"
#include "tp_reply.hpp"
#include "tp_service_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::tp_service_detail {
namespace {
class TpOutput final : public cmd::Output {
  public:
    explicit TpOutput(cmd::Output& output)
        : output_(&output), started_(now()), progress_(started_) {}
    bool write(std::span<const char> bytes) override {
        if (expired() || !output_->write(bytes)) {
            return false;
        }
        progress_ = now();
        return !expired();
    }
    bool flush() override {
        if (expired() || !output_->flush()) {
            return false;
        }
        progress_ = now();
        return !expired();
    }

  private:
    static std::uint64_t now() {
        return static_cast<std::uint64_t>(esp_timer_get_time());
    }
    [[nodiscard]] bool expired() const {
        constexpr std::uint64_t kTotalUs = 30000000;
        constexpr std::uint64_t kProgressUs = 5000000;
        const auto kNow = now();
        return kNow - started_ >= kTotalUs || kNow - progress_ >= kProgressUs;
    }
    cmd::Output* output_;
    std::uint64_t started_;
    std::uint64_t progress_;
};
}
cmd::ExtensionSyntax TpService::syntax() const {
    constexpr std::uint64_t kInputTimeoutUs = 5000000;
    return {
        .prefix = {'T', 'P'}, .line_bytes = tp20::kLineBytes, .input_timeout_us = kInputTimeoutUs};
}
bool TpService::permits_command(std::string_view token, const cmd::State& state) const {
    return cmd::mixed_command_allowed(token, state);
}
bool TpService::execute(std::string_view command, cmd::Input& input, cmd::Output& output,
                        const cmd::State& state) {
    if (engine_ == nullptr || worker_ == nullptr || command.size() > command_.size()) {
        return false;
    }

    while (detaching_.load()) {
        if (!input.connected()) {
            return false;
        }
        vTaskDelay(1);
    }
    active_ = true;
    foreground_ = true;
    std::ranges::copy(command, command_.begin());
    const std::string_view kCommand{command_.data(), command.size()};
    if (xQueueSend(requests_, &kCommand, 0) != pdTRUE) {
        detach();
        return false;
    }
    xTaskNotifyGive(worker_);
    const auto kReply = await_reply(input);
    discard_early_input(input);
    TpOutput bounded_output{output};
    if (!kReply ||
        !emit_tp_reply({.command = command, .response = *kReply}, state, bounded_output)) {
        detach();
        return false;
    }
    consumed_ = true;
    foreground_ = false;
    xTaskNotifyGive(worker_);
    return true;
}
void TpService::discard_early_input(cmd::Input& input) {

    constexpr std::size_t kBudget = 8192;
    for (std::size_t index = 0; index < kBudget; ++index) {
        char byte{};
        if (input.read(byte) != cmd::InputResult::kByte) {
            break;
        }
    }
}
bool TpService::read_foreground_input(cmd::Input& input) {
    constexpr std::size_t kReadBudget = 64;
    for (std::size_t byte = 0; byte < kReadBudget; ++byte) {
        char value{};
        const auto kRead = input.read(value);
        if (kRead == cmd::InputResult::kDisconnected) {
            return false;
        }
        if (kRead != cmd::InputResult::kByte) {
            break;
        }
        if (value == '\x03') {
            cancelled_ = true;
        }
    }
    return true;
}
std::optional<std::string_view> TpService::await_reply(cmd::Input& input) {
    std::string_view reply;
    while (xQueueReceive(replies_, &reply, 0) != pdTRUE) {
        if (!input.connected() || !read_foreground_input(input)) {
            detach();
            return std::nullopt;
        }
        vTaskDelay(1);
    }
    return reply;
}
bool TpService::owns_bus() const {
    return active_.load();
}
void TpService::detach() {
    foreground_ = false;
    detaching_ = true;
    detach_requested_ = true;
    xTaskNotifyGive(worker_);
}
bool TpService::consume_input(std::span<const char> bytes) {
    if (!foreground_.load()) {
        return false;
    }
    if (std::ranges::find(bytes, '\x03') != bytes.end()) {
        cancelled_ = true;
        xTaskNotifyGive(worker_);
    }
    return true;
}
}
