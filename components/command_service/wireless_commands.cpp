#include "wireless_commands.hpp"

#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "host_link/remote.hpp"
#include "host_link/wireless.hpp"
#include "wifi_scan_command.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace obd2 {
namespace {
cmd::Execution answer(cmd::Replies& replies, bool accepted) {
    const auto kKind = accepted ? cmd::ReplyKind::kOk : cmd::ReplyKind::kError;
    return {.kind = kKind, .delivered = replies.write(kKind, accepted ? "OK" : "ERROR")};
}
cmd::Execution data(cmd::Replies& replies, std::string_view text) {
    return {.kind = cmd::ReplyKind::kData,
            .delivered = replies.write(cmd::ReplyKind::kData, text) &&
                         replies.write(cmd::ReplyKind::kOk, "OK")};
}
std::optional<char> escaped_byte(std::string_view& input, char byte) {
    if (byte != '\\') {
        return byte;
    }
    if (input.empty()) {
        return std::nullopt;
    }
    byte = input.front();
    input.remove_prefix(1);
    constexpr std::size_t kHexDigits = 2;
    constexpr std::uint32_t kExtendedStart = 0x80;
    constexpr std::uint32_t kMaximumByte = 0xFF;
    if (byte == 'x' && input.size() >= kHexDigits) {
        const auto kValue = cmd::hex_number(input.substr(0, kHexDigits));
        if (!kValue || *kValue < kExtendedStart || *kValue > kMaximumByte) {
            return std::nullopt;
        }
        input.remove_prefix(kHexDigits);
        return static_cast<char>(*kValue);
    }
    return std::string_view{R"(\",)"}.find(byte) != std::string_view::npos ? std::optional{byte}
                                                                           : std::nullopt;
}
bool quoted(std::string_view& input, std::span<char> output) {
    if (!input.starts_with('"')) {
        return false;
    }
    input.remove_prefix(1);
    std::size_t length{};
    while (!input.empty()) {
        char byte = input.front();
        input.remove_prefix(1);
        if (byte == '"') {
            output[length] = '\0';
            return true;
        }
        const auto kDecoded = escaped_byte(input, byte);
        if (!kDecoded) {
            return false;
        }
        byte = *kDecoded;
        if (static_cast<unsigned char>(byte) < ' ' || byte == '\x7f' ||
            length + 1 >= output.size()) {
            return false;
        }
        output[length++] = byte;
    }
    return false;
}
bool ap_parameters(std::string_view& input, link::Credentials& result) {
    if (!input.starts_with(',')) {
        return false;
    }
    input.remove_prefix(1);
    const auto kComma = input.find(',');
    if (kComma == std::string_view::npos) {
        return false;
    }
    const auto kChannel = cmd::decimal_number(input.substr(0, kComma));
    const auto kSecurity = input.substr(kComma + 1);
    constexpr std::uint32_t kMaximumChannel = 11;
    if (!kChannel || *kChannel == 0 || *kChannel > kMaximumChannel || kSecurity != "0" ||
        result.secured) {
        return false;
    }
    result.channel = static_cast<std::uint8_t>(*kChannel);
    input = {};
    return true;
}
std::optional<link::Credentials> credentials(std::string_view original, bool access_point) {
    const auto kEqual = original.find('=');
    if (kEqual == std::string_view::npos) {
        return std::nullopt;
    }
    auto input = original.substr(kEqual + 1);
    link::Credentials result;
    if (!quoted(input, result.ssid) || !input.starts_with(',')) {
        return std::nullopt;
    }
    input.remove_prefix(1);
    if (!quoted(input, result.password)) {
        return std::nullopt;
    }
    result.secured = result.password.front() != '\0';
    if (access_point && !ap_parameters(input, result)) {
        return std::nullopt;
    }

    return input.empty() && link::valid_credentials(result) ? std::optional{result} : std::nullopt;
}

cmd::Execution current_mode(cmd::Replies& replies) {
    switch (link::mode()) {
    case link::Mode::kStation:
        return data(replies, "+CWMODE:1");
    case link::Mode::kAccessPoint:
        return data(replies, "+CWMODE:2");
    case link::Mode::kSwitching:
    default:
        return answer(replies, false);
    }
}

cmd::Execution configure(const cmd::Command& command, cmd::Replies& replies) {
    const bool kAp = command.canonical().starts_with("AT+CWSAP=");
    const auto kCredentials = credentials(command.original(), kAp);
    if (!kCredentials) {
        return answer(replies, false);
    }
    return answer(replies,
                  kAp ? link::configure_ap(*kCredentials) : link::prepare_station(*kCredentials));
}

std::optional<link::Mode> requested_mode(std::string_view token) {
    if (token == "AT+CWQAP") {
        return link::Mode::kAccessPoint;
    }
    if (token == "AT+CWMODE=1") {
        return link::Mode::kStation;
    }
    if (token == "AT+CWMODE=2") {
        return link::Mode::kAccessPoint;
    }
    return std::nullopt;
}

cmd::Execution query_ap(cmd::Replies& replies, bool factory) {
    link::Credentials ap;
    const bool kLoaded = factory ? link::default_access_point(ap) : link::access_point(ap);
    if (!kLoaded) {
        return answer(replies, false);
    }
    return data(replies, R"(+CWSAP:")" + escaped_ssid(ap.ssid.data()) + R"(","",)" +
                             std::to_string(ap.channel) + ",0");
}

cmd::Execution query_mdns(cmd::Replies& replies, bool factory) {
    const auto kHostname = factory ? link::default_hostname() : link::hostname();
    if (kHostname.front() == 0) {
        return answer(replies, false);
    }
    return data(replies, std::string{"+MDNS:"} + kHostname.data() + ".local");
}

cmd::Execution query_remote(cmd::Replies& replies) {
    const auto kStatus = link::remote_status();
    if (kStatus == "OFF") {
        return data(replies, "+REMOTE:OFF");
    }
    if (!replies.write(cmd::ReplyKind::kData, "+REMOTE:" + kStatus)) {
        return cmd::Execution{.kind = cmd::ReplyKind::kData, .delivered = false};
    }
    return data(replies, "+REMOTESTATS:" + link::remote_stats());
}

std::optional<cmd::Execution> query_command(std::string_view token, cmd::Replies& replies) {
    if (token == "AT+REMOTE?") {
        return query_remote(replies);
    }
    if (token == "AT+MDNS?" || token == "AT+MDNSDEFAULT?") {
        return query_mdns(replies, token == "AT+MDNSDEFAULT?");
    }
    if (token == "AT+CWSAP?" || token == "AT+CWSAPDEFAULT?") {
        return query_ap(replies, token == "AT+CWSAPDEFAULT?");
    }
    if (token == "AT+CWLAP") {
        return wifi_scan_command(replies);
    }
    if (token == "AT+CWMODE?") {
        return current_mode(replies);
    }
    return std::nullopt;
}

}
std::optional<cmd::Execution> wireless_command(const cmd::Command& command, cmd::Replies& replies) {
    const auto kToken = command.canonical();
    if (kToken == "AT+CWMODE=0" || kToken == "AT+CWMODE=3") {
        return answer(replies, false);
    }
    if (const auto kQuery = query_command(kToken, replies)) {
        return kQuery;
    }
    if (const auto kMode = requested_mode(kToken)) {
        return answer(replies, link::prepare(*kMode));
    }
    if (kToken.starts_with("AT+REMOTE=")) {
        const auto kInput = command.original();
        return answer(replies, link::configure_remote(kInput.substr(kInput.find('=') + 1)));
    }
    if (kToken.starts_with("AT+MDNS=")) {
        auto input = command.original().substr(command.original().find('=') + 1);
        link::Hostname name{};
        return answer(replies, quoted(input, name) && input.empty() &&
                                   link::configure_hostname(name.data()));
    }
    if (kToken.starts_with("AT+CWJAP=") || kToken.starts_with("AT+CWSAP=")) {
        return configure(command, replies);
    }
    return std::nullopt;
}
}
