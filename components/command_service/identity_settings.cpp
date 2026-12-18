#include "identity_settings.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/identity_store.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace obd2 {
namespace {
struct Field {
    std::string_view name;
    std::string_view prefix;
    config::IdentitySlot slot;
};
constexpr std::array kFields{
    Field{.name = "ATI", .prefix = "+ATI:", .slot = config::IdentitySlot::kAti},
    Field{.name = "STI", .prefix = "+STI:", .slot = config::IdentitySlot::kSti},
    Field{.name = "STMFR", .prefix = "+STMFR:", .slot = config::IdentitySlot::kManufacturer},
};

cmd::Execution error(cmd::Replies& replies) {
    return {.kind = cmd::ReplyKind::kError,
            .delivered = replies.write(cmd::ReplyKind::kError, "ERROR")};
}

// Hex protects case, spaces and delimiters from command normalization.
// An empty manufacturer is distinguishable from a literal question mark.
cmd::Execution read_settings(config::IdentityStore& storage, cmd::Replies& replies) {
    bool sent = replies.begin_data();
    for (const auto& field : kFields) {
        const auto kRead = storage.read_identity(field.slot);
        const auto kText = config::identity_response(kRead, field.slot);
        if (!kText) {
            return error(replies);
        }
        std::array<std::uint8_t, config::kIdentityTextCapacity> bytes{};
        std::size_t size{};
        for (const auto kByte : *kText) {
            bytes.at(size++) = static_cast<std::uint8_t>(kByte);
        }
        sent = sent && replies.hex_line(std::span{bytes}.first(size), {.prefix = field.prefix}) ==
                           cmd::HexLineResult::kWritten;
    }
    return {.kind = cmd::ReplyKind::kData, .delivered = sent};
}
bool store(config::IdentityStore& storage, config::IdentitySlot slot, std::string_view hex) {
    constexpr std::size_t kByteWidth = 2;
    if (hex.size() % kByteWidth != 0 || hex.size() / kByteWidth > config::identity_text_max(slot)) {
        return false;
    }
    config::IdentityText value;
    while (!hex.empty()) {
        const auto kByte = cmd::hex_number(hex.substr(0, kByteWidth));
        if (!kByte) {
            return false;
        }
        value.bytes.at(value.length++) = static_cast<char>(*kByte);
        hex.remove_prefix(kByteWidth);
    }
    return storage.store_identity(slot, value) == config::IdentityWriteResult::kStored;
}
}
cmd::Execution identity_settings(std::string_view token, config::IdentityStore& storage,
                                 cmd::Replies& replies) {
    if (token == "AT+ID?") {
        return read_settings(storage, replies);
    }
    constexpr std::string_view kSet = "AT+ID=";
    if (!token.starts_with(kSet)) {
        return error(replies);
    }
    token.remove_prefix(kSet.size());
    const auto kComma = token.find(',');
    for (const auto& field : kFields) {
        if (kComma != std::string_view::npos && token.substr(0, kComma) == field.name &&
            store(storage, field.slot, token.substr(kComma + 1))) {
            return {.kind = cmd::ReplyKind::kOk,
                    .delivered = replies.write(cmd::ReplyKind::kOk, "OK")};
        }
    }
    return error(replies);
}
}
