#include "user_byte_commands.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/read_state.hpp"
#include "config_core/user_byte_store.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
Execution answer(Replies& replies, bool stored) {
    const auto kKind = stored ? ReplyKind::kOk : ReplyKind::kError;
    return {.kind = kKind, .delivered = replies.write(kKind, stored ? "OK" : "?")};
}
Execution read(config::UserByteStore* storage, Replies& replies) {
    if (storage == nullptr) {
        return answer(replies, false);
    }
    const auto kRead = storage->read_user_byte();
    const bool kPresent = kRead.state == config::ReadState::kPresent;
    if (!kPresent && kRead.state != config::ReadState::kUnset) {

        return answer(replies, false);
    }

    const auto kValue = kPresent ? kRead.value : config::kUnsetUserByteResponse;
    FrameText text;
    text.hex(kValue, HexWidth::kByte);
    return {.kind = ReplyKind::kData, .delivered = replies.write(ReplyKind::kData, text.view())};
}
}
std::optional<Execution> apply_user_byte(std::string_view command, config::UserByteStore* storage,
                                         Replies& replies) {
    if (command == "ATRD") {
        return read(storage, replies);
    }
    constexpr std::string_view kSave = "ATSD";
    if (!command.starts_with(kSave)) {
        return std::nullopt;
    }
    const auto kArgument = command.substr(kSave.size());
    constexpr std::size_t kByteDigits = 2;
    const auto kByte = kArgument.size() == kByteDigits ? hex_number(kArgument) : std::nullopt;
    if (!kByte || storage == nullptr) {
        return answer(replies, false);
    }

    return answer(replies, storage->store_user_byte(static_cast<std::uint8_t>(*kByte)) ==
                               config::WriteResult::kStored);
}
}
