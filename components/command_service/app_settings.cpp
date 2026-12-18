#include "app_settings.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "config_nvs/app_list.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace obd2 {
namespace {
bool save_list(std::string_view token, config::AppList& list) {
    constexpr std::string_view kPrefix = "AT+APPS=";
    if (!token.starts_with(kPrefix)) {
        return false;
    }
    token.remove_prefix(kPrefix.size());
    constexpr std::size_t kDigits = 2;
    if (token.size() % kDigits != 0 || token.size() / kDigits > config::kMaxAppBytes) {
        return false;
    }
    std::size_t index{};
    while (!token.empty()) {
        const auto kByte = cmd::hex_number(token.substr(0, kDigits));
        if (!kByte || *kByte == 0) {
            return false;
        }
        list.at(index++) = static_cast<char>(*kByte);
        token.remove_prefix(kDigits);
    }
    return config::store_apps(list);
}
}
cmd::Execution app_settings(std::string_view token, cmd::Replies& replies) {
    config::AppList list{};
    if (token == "AT+APPS?" && config::load_apps(list)) {
        const void* const kData = list.data();
        const std::span kBytes{static_cast<const std::uint8_t*>(kData),
                               std::string_view{list.data()}.size()};
        const bool kSent = replies.begin_data() && replies.hex_line(kBytes, {.prefix = "+APPS:"}) ==
                                                       cmd::HexLineResult::kWritten;
        return {.kind = cmd::ReplyKind::kData, .delivered = kSent};
    }
    const bool kSaved = save_list(token, list);
    const auto kKind = kSaved ? cmd::ReplyKind::kOk : cmd::ReplyKind::kError;
    return {.kind = kKind, .delivered = replies.write(kKind, kSaved ? "OK" : "ERROR")};
}
}
