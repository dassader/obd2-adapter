#include "ota_commands.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/command.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/replies.hpp"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "ota_update/update.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>

namespace obd2 {
namespace {
std::optional<ota::Digest> parse_digest(std::string_view text) {
    constexpr std::size_t kHexPerByte = 2;
    constexpr std::size_t kQuotes = 2;
    if (text.size() != (ota::kDigestBytes * kHexPerByte) + kQuotes || text.front() != '"' ||
        text.back() != '"') {
        return std::nullopt;
    }
    text.remove_prefix(1);
    ota::Digest digest{};
    for (std::size_t index = 0; index < digest.size(); ++index) {
        const auto kByte = cmd::hex_number(text.substr(index * kHexPerByte, kHexPerByte));
        if (!kByte) {
            return std::nullopt;
        }
        digest.at(index) = static_cast<std::uint8_t>(*kByte);
    }
    return digest;
}
std::optional<std::size_t> number(std::string_view text) {
    std::size_t value{};
    const auto kResult =
        std::from_chars(std::to_address(text.begin()), std::to_address(text.end()), value);
    return kResult.ec == std::errc{} && kResult.ptr == std::to_address(text.end())
               ? std::optional{value}
               : std::nullopt;
}
std::string_view phase_name(ota::Phase phase) {
    switch (phase) {
    case ota::Phase::kReceiving:
        return "RECEIVING";
    case ota::Phase::kCommitted:
        return "COMMITTED";
    case ota::Phase::kIdle:
    default:
        return "IDLE";
    }
}
bool decimal(cmd::Output& output, std::size_t value) {
    constexpr std::size_t kNumberBytes = 24;
    std::array<char, kNumberBytes> text{};
    const auto kResult = std::to_chars(text.data(), std::to_address(text.end()), value);
    return kResult.ec == std::errc{} &&
           output.write(
               std::span{text.data(), static_cast<std::size_t>(kResult.ptr - text.data())});
}
}
bool OtaCommands::reply(cmd::Output& output, std::string_view text) const {
    cmd::Replies replies{output, *state_};
    const auto kKind = text == "OK" ? cmd::ReplyKind::kOk : cmd::ReplyKind::kError;
    return replies.write(kKind, text) && replies.finish();
}
bool OtaCommands::begin(std::string_view parameters) {
    const auto kComma = parameters.find(',');
    if (kComma == std::string_view::npos) {
        return false;
    }
    const auto kSize = number(parameters.substr(0, kComma));
    const auto kDigest = parse_digest(parameters.substr(kComma + 1));
    if (!kSize || !kDigest || update_.phase() != ota::Phase::kIdle || bus_ == nullptr) {
        return false;
    }
    return bus_->close() == can::BusResult::kOk && update_.begin(*kSize, *kDigest);
}
bool OtaCommands::receive(std::size_t length, cmd::Input& input) {
    constexpr std::int64_t kBlockTimeoutUs = 10000000;
    const auto kStarted = esp_timer_get_time();
    std::size_t received{};
    while (received < length && esp_timer_get_time() - kStarted < kBlockTimeoutUs) {
        char byte{};
        const auto kResult = input.read(byte);
        if (kResult == cmd::InputResult::kDisconnected) {
            return false;
        }
        if (kResult == cmd::InputResult::kByte) {
            block_.at(received++) = static_cast<std::uint8_t>(byte);
        } else {
            vTaskDelay(1);
        }
    }
    return received == length && input.connected();
}
bool OtaCommands::write(std::string_view parameters, cmd::Input& input, cmd::Output& output) {
    const auto kComma = parameters.find(',');
    if (kComma == std::string_view::npos) {
        return reply(output, "ERROR");
    }
    const auto kOffset = number(parameters.substr(0, kComma));
    const auto kLength = number(parameters.substr(kComma + 1));
    if (!kOffset || !kLength || !update_.accepts(*kOffset, *kLength)) {
        return reply(output, "ERROR");
    }
    if (!cmd::write_text(output, ">") || !output.flush()) {
        detach();
        return false;
    }
    if (!receive(*kLength, input)) {
        static_cast<void>(update_.abort());
        quarantined_ = true;
        static_cast<void>(reply(output, "ERROR"));
        return false;
    }
    return reply(output,
                 update_.write(*kOffset, std::span{block_}.first(*kLength)) ? "OK" : "ERROR");
}
bool OtaCommands::status(cmd::Output& output) const {
    const auto* running = esp_ota_get_running_partition();
    const auto* selected = esp_ota_get_boot_partition();
    if (running == nullptr || selected == nullptr) {
        return reply(output, "ERROR");
    }
    const bool kWritten = cmd::write_text(output, "+OTA:") &&
                          cmd::write_text(output, phase_name(update_.phase())) &&
                          cmd::write_text(output, ",") && decimal(output, update_.offset()) &&
                          cmd::write_text(output, ",") && decimal(output, update_.size()) &&
                          cmd::write_text(output, state_->linefeeds ? "\r\n" : "\r");
    return kWritten && cmd::write_text(output, "+OTABOOT:") &&
           cmd::write_text(output, std::data(running->label)) && cmd::write_text(output, ",") &&
           cmd::write_text(output, std::data(selected->label)) &&
           cmd::write_text(output, state_->linefeeds ? "\r\n" : "\r") && reply(output, "OK");
}
bool OtaCommands::restart(cmd::Output& output) {
    if (!reply(output, "OK")) {
        return false;
    }
    constexpr std::uint32_t kReplyDrainMs = 250;
    vTaskDelay(pdMS_TO_TICKS(kReplyDrainMs));
    esp_restart();
    return false;
}
std::optional<bool> OtaCommands::execute(std::string_view command, cmd::Input& input,
                                         cmd::Output& output) {
    const cmd::Command kCommand{command, state_->text_allocate};
    if (!kCommand.valid()) {
        return reply(output, "OUT OF MEMORY");
    }
    const auto kToken = kCommand.canonical();
    const bool kOta = kToken.starts_with("AT+OTA");
    const bool kReset = kToken == "AT+RST";
    if (!kOta && !kReset && update_.phase() == ota::Phase::kIdle) {
        return std::nullopt;
    }
    if (state_->batching || kToken.find('|') != std::string_view::npos) {
        return reply(output, "ERROR");
    }
    if (extensions_->owns_bus() || !state_->periodic.empty() || manager_->lin_active()) {
        return reply(output, "BUS BUSY");
    }
    return dispatch(kToken, input, output);
}
std::optional<bool> OtaCommands::update_control(std::string_view token, cmd::Output& output) {
    if (token == "AT+OTA?") {
        return status(output);
    }
    if (token == "AT+OTAABORT") {
        return reply(output, update_.abort() ? "OK" : "ERROR");
    }
    if (token == "AT+OTACOMMIT") {
        return reply(output, update_.commit() ? "OK" : "ERROR");
    }
    return std::nullopt;
}
bool OtaCommands::dispatch(std::string_view token, cmd::Input& input, cmd::Output& output) {
    if (const auto kResult = update_control(token, output)) {
        return *kResult;
    }
    if (token.starts_with("AT+OTABEGIN=")) {
        return reply(output,
                     begin(token.substr(std::string_view{"AT+OTABEGIN="}.size())) ? "OK" : "ERROR");
    }
    if (token.starts_with("AT+OTAWRITE=")) {
        return write(token.substr(std::string_view{"AT+OTAWRITE="}.size()), input, output);
    }
    return token == "AT+RST" ? restart(output) : reply(output, "ERROR");
}
void OtaCommands::detach() {
    static_cast<void>(update_.abort());
    quarantined_ = false;
}
}
