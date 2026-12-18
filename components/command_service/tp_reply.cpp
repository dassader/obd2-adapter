#include "tp_reply.hpp"

#include "cmd_core/frame_text.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "tp20_core/codec.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2 {
namespace {
std::string_view field(std::string_view record, std::string_view key) {
    const auto kPosition = record.find(key);
    if (kPosition == std::string_view::npos) {
        return {};
    }
    const auto kValue = record.substr(kPosition + key.size());
    return kValue.substr(0, kValue.find_first_of(",\r"));
}
std::string_view error_text(std::string_view error) {
    struct Rule {
        std::string_view name;
        std::string_view detail;
        std::string_view text;
    };
    constexpr std::array kRules{
        Rule{.name = "SYNTAX", .detail = "", .text = "?"},
        Rule{.name = "RANGE", .detail = "", .text = "?"},
        Rule{.name = "LIMIT", .detail = "PAYLOAD", .text = "?"},
        Rule{.name = "LIMIT", .detail = "LINE", .text = "?"},
        Rule{.name = "LIMIT", .detail = "MEMORY", .text = "OUT OF MEMORY"},
        Rule{.name = "LIMIT", .detail = "OUTPUT", .text = "OUT OF MEMORY"},
        Rule{.name = "LIMIT", .detail = "", .text = "BUFFER FULL"},
        Rule{.name = "TIMEOUT", .detail = "HOST_RX", .text = "NO DATA"},
        Rule{.name = "CANCELLED", .detail = "", .text = "STOPPED"},
        Rule{.name = "STATE", .detail = "DIALOG", .text = "DIALOG OPEN"},
        Rule{.name = "STATE", .detail = "RX_PENDING", .text = "RX PENDING"},
        Rule{.name = "NO_CHANNEL", .detail = "", .text = "NO CHANNEL"},
        Rule{.name = "CLOSED", .detail = "", .text = "CHANNEL CLOSED"},
        Rule{.name = "STATE", .detail = "RETAINED", .text = "CHANNEL CLOSED"},
        Rule{.name = "BUSY", .detail = "", .text = "BUS BUSY"},
        Rule{.name = "STATE", .detail = "TRANSPORT", .text = "BUS BUSY"},
        Rule{.name = "CAN", .detail = "", .text = "CAN ERROR"},
        Rule{.name = "TIMEOUT", .detail = "ACK", .text = "ACK TIMEOUT"},
        Rule{.name = "TIMEOUT", .detail = "TEST", .text = "PROBE TIMEOUT"},
        Rule{.name = "TIMEOUT", .detail = "CLOSE", .text = "CLOSE TIMEOUT"},
        Rule{.name = "TIMEOUT", .detail = "OPEN", .text = "UNABLE TO CONNECT"},
        Rule{.name = "TIMEOUT", .detail = "PARAM", .text = "UNABLE TO CONNECT"},
        Rule{.name = "REJECT", .detail = "", .text = "UNABLE TO CONNECT"}};
    const auto kName = error.substr(4, error.find(',') - 4);
    const auto kDetail = field(error, "DETAIL=");
    for (const auto& rule : kRules) {
        if (rule.name == kName && (rule.detail.empty() || rule.detail == kDetail)) {
            return rule.text;
        }
    }
    return "DATA ERROR";
}

std::optional<cmd::FrameText> payload_prefix(std::string_view record, const cmd::State& state) {
    cmd::FrameText prefix;
    if (state.presentation.headers) {
        const auto kIdentifier = tp20::hexadecimal(field(record, "CANID="));
        if (!kIdentifier) {
            return std::nullopt;
        }
        prefix.hex(*kIdentifier, cmd::HexWidth::kCan11);
        if (state.presentation.spaces) {
            prefix.character(' ');
        }
    }
    return prefix;
}
bool payload_reply(std::string_view record, const cmd::State& state, cmd::Replies& replies) {
    const auto kSeparator = record.find('\r');
    if (kSeparator == std::string_view::npos) {
        return false;
    }
    const auto kData = record.substr(kSeparator + 1);
    const auto kText = kData.substr(0, kData.find('\r'));
    constexpr std::size_t kHexByte = 2;
    if (kText.empty() || kText.size() % kHexByte != 0 ||
        kText.size() / kHexByte > tp20::kMessageBytes) {
        return false;
    }
    std::array<std::uint8_t, tp20::kMessageBytes> bytes{};
    const auto kSize = kText.size() / kHexByte;
    for (std::size_t offset = 0; offset < kSize; ++offset) {
        const auto kValue = tp20::hexadecimal(kText.substr(offset * kHexByte, kHexByte));
        if (!kValue) {
            return false;
        }
        bytes.at(offset) = static_cast<std::uint8_t>(*kValue);
    }
    const auto kPrefix = payload_prefix(record.substr(0, kSeparator), state);
    if (!kPrefix) {
        return false;
    }
    return replies.begin_data() &&
           replies.hex_line(std::span{bytes}.first(kSize),
                            {.spaces = state.presentation.spaces, .prefix = kPrefix->view()}) ==
               cmd::HexLineResult::kWritten &&
           replies.finish();
}
bool status_reply(std::string_view text, cmd::Replies& replies) {
    if (!replies.begin_data()) {
        return false;
    }
    while (!text.empty()) {
        const auto kEnd = text.find('\r');
        const auto kRecord = text.substr(0, kEnd);
        if (!kRecord.starts_with("TP:")) {
            break;
        }
        if (!replies.line(kRecord)) {
            return false;
        }
        if (kEnd == std::string_view::npos) {
            break;
        }
        text.remove_prefix(kEnd + 1);
    }
    return replies.finish();
}
bool parameter_reply(std::string_view record, cmd::Output& output, cmd::Replies& replies) {
    const auto kBs = field(record, "BS=");
    const auto kT1 = field(record, "T1=");
    const auto kT3 = field(record, "T3=");
    return replies.begin_data() && cmd::write_text(output, kBs) && cmd::write_text(output, kT1) &&
           replies.line(kT3) && replies.finish();
}

}

bool emit_tp_reply(const TpExchange& exchange, const cmd::State& state, cmd::Output& output) {
    cmd::Replies replies{output, state};
    const auto kError = exchange.response.find("ERR:");
    if (kError != std::string_view::npos) {
        return replies.write(cmd::ReplyKind::kError,
                             error_text(exchange.response.substr(kError))) &&
               replies.finish();
    }
    if (exchange.response.starts_with("TP:RX,")) {
        return payload_reply(exchange.response, state, replies);
    }
    if (exchange.command == "TPST") {
        return status_reply(exchange.response, replies);
    }
    if (exchange.command == "TPI") {
        return replies.write(cmd::ReplyKind::kData, tp20::kProfile) && replies.finish();
    }
    if (exchange.command == "TPP") {
        return parameter_reply(exchange.response, output, replies);
    }
    if (exchange.command == "TPTO") {
        return replies.write(cmd::ReplyKind::kData, field(exchange.response, "MS=")) &&
               replies.finish();
    }
    return replies.write(cmd::ReplyKind::kOk, "OK") && replies.finish();
}
}
