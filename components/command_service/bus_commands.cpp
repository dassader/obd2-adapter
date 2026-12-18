#include "bus_commands.hpp"

#include "bus_manager/manager.hpp"
#include "can_core/bus.hpp"
#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "lin_commands/commands.hpp"
#include "lin_core/bus.hpp"
#include "wireless_commands.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace obd2 {
namespace {
cmd::Execution reply(cmd::Replies& replies, std::string_view text) {
    auto kind = cmd::ReplyKind::kData;
    if (text == "OK") {
        kind = cmd::ReplyKind::kOk;
    }
    if (text == "?" || text == "ERROR" || text == "BUS BUSY") {
        kind = cmd::ReplyKind::kError;
    }
    return {.kind = kind, .delivered = replies.write(kind, text)};
}
bool row(cmd::Replies& replies, std::string_view type, unsigned index, std::string_view driver) {
    cmd::FrameText text;
    text.append(type);
    constexpr std::size_t kDigits = 10;
    std::array<char, kDigits> digits{};
    const auto kNumber = std::to_chars(digits.data(), std::to_address(digits.end()), index);
    text.append({digits.data(), kNumber.ptr});
    text.character(',');
    text.append(driver);
    return replies.line(text.view());
}
cmd::Execution list(const bus::Manager& manager, cmd::Replies& replies) {
    bool sent = replies.begin_data();
    unsigned index = 0;
    for (const auto& port : manager.can_ports()) {
        ++index;
        sent = sent && row(replies, "CAN", index, port.name);
    }
    index = 0;
    for (const auto& port : manager.lin_ports()) {
        ++index;
        sent = sent && row(replies, "LIN", index, port.name);
    }
    return {.kind = cmd::ReplyKind::kData, .delivered = sent};
}
cmd::Execution counters(const bus::Manager& manager, cmd::Replies& replies) {
    bool sent = replies.begin_data();
    unsigned index = 0;
    for (const auto& port : manager.can_ports()) {
        ++index;
        const auto kStats = port.driver->counters();
        if (!kStats) {
            sent = sent && row(replies, "CAN", index, "N/A");
            continue;
        }
        // One decimal counter per line also fits ten-digit values.
        const auto kField = [&](std::string_view label, std::uint32_t value) {
            cmd::FrameText text;
            text.append(label);
            constexpr std::size_t kDigits = 10;
            std::array<char, kDigits> digits{};
            const auto kNumber = std::to_chars(digits.data(), std::to_address(digits.end()), value);
            text.append({digits.data(), kNumber.ptr});
            return row(replies, "CAN", index, text.view());
        };
        sent = sent && kField("RX=", kStats->received) && kField("TX=", kStats->transmitted) &&
               kField("ACK_ERR=", kStats->ack_errors) && kField("BIT_ERR=", kStats->bit_errors) &&
               kField("SUBMIT=", kStats->submitted) &&
               kField("TX_ECC=", kStats->tx_error_capture) && kField("BUS_OFF=", kStats->bus_off);
    }
    return {.kind = cmd::ReplyKind::kData, .delivered = sent};
}
cmd::Execution led_status(const bus::Board& board, cmd::Replies& replies) {
    if (board.led_duty == nullptr) {
        return reply(replies, "?");
    }
    auto duty = board.led_duty(0);
    if (!duty) {
        return reply(replies,
                     board.active.find("PWM,") != std::string_view::npos ? "ERROR" : "OFF");
    }
    bool sent = replies.begin_data();
    unsigned index = 0;
    while (duty && sent) {
        constexpr std::size_t kDigits = 10;
        std::array<char, kDigits> digits{};
        const auto kNumber = std::to_chars(digits.data(), std::to_address(digits.end()), *duty);
        ++index;
        sent = row(replies, "LED", index, {digits.data(), kNumber.ptr});
        duty = board.led_duty(index);
    }
    return {.kind = cmd::ReplyKind::kData, .delivered = sent};
}
cmd::Execution hardware(const bus::Manager& manager, std::string_view token,
                        cmd::Replies& replies) {
    const auto& board = manager.board();
    if (token == "AT+HW?") {
        return reply(replies, board.active);
    }
    if (token == "AT+HWSAVED?" && board.saved != nullptr) {
        return reply(replies, board.saved());
    }
    if (token == "AT+HWDEFAULT?") {
        return reply(replies, board.defaults);
    }
    if (token == "AT+HWDRIVERS?") {
        return reply(replies, board.drivers);
    }
    if (token == "AT+HWPINS?") {
        return reply(replies, board.pins);
    }
    constexpr std::string_view kSet = "AT+HW=";
    if (!token.starts_with(kSet) || board.save == nullptr) {
        return reply(replies, "?");
    }
    if (manager.lin_active()) {
        return reply(replies, "BUS BUSY");
    }
    return reply(replies, board.save(token.substr(kSet.size())) ? "OK" : "ERROR");
}
cmd::Execution select_lin(bus::Manager& manager, std::string_view token, cmd::Replies& replies) {
    constexpr std::string_view kSelect = "AT+LINBUS=";
    if (token.starts_with(kSelect)) {
        const auto kIndex = cmd::decimal_number(token.substr(kSelect.size()));
        return reply(replies, kIndex && manager.select_lin(*kIndex) ? "OK" : "?");
    }
    if (token == "AT+LINBUS?") {
        if (manager.selected_lin() == 0) {
            return reply(replies, "?");
        }
        return cmd::Execution{.kind = cmd::ReplyKind::kData,
                              .delivered = replies.decimal(manager.selected_lin())};
    }
    return reply(replies, "?");
}
}
std::optional<cmd::Execution> bus_command(bus::Manager& manager, lin::Connection connection,
                                          const cmd::Command& command, cmd::Replies& replies) {
    const auto kToken = command.canonical();
    if (kToken == "AT+LED?") {
        return led_status(manager.board(), replies);
    }
    if (kToken == "AT+CANSTATS?") {
        return counters(manager, replies);
    }
    if (kToken == "AT+BUSLIST?") {
        return list(manager, replies);
    }
    if (kToken.starts_with("AT+HW")) {
        return hardware(manager, kToken, replies);
    }
    if (kToken.starts_with("AT+LINBUS")) {
        return select_lin(manager, kToken, replies);
    }
    if (kToken.starts_with("LT")) {
        auto* port = manager.current_lin();
        return port == nullptr ? reply(replies, "?")
                               : lin::command(*port, connection, kToken, replies);
    }
    return wireless_command(command, replies);
}
}
