#include "command_reply.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/replies.hpp"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace obd2::lin {
std::string_view message(Result result) {
    switch (result) {
    case Result::kOk:
        return "OK";
    case Result::kNoData:
        return "NO DATA";
    case Result::kPartial:
        return "PARTIAL DATA";
    case Result::kChecksum:
        return "CHECKSUM ERROR";
    case Result::kOverflow:
        return "OVERFLOW";
    case Result::kError:
    default:
        return "LIN ERROR";
    }
}
cmd::Execution reply(cmd::Replies& replies, std::string_view text) {
    auto kind = cmd::ReplyKind::kError;
    if (text == "OK") {
        kind = cmd::ReplyKind::kOk;
    }
    if (text == "NO DATA") {
        kind = cmd::ReplyKind::kNoData;
    }
    return {.kind = kind, .delivered = replies.write(kind, text)};
}
cmd::Execution data(cmd::Replies& replies, const cmd::FrameText& line) {
    return {.kind = cmd::ReplyKind::kData,
            .delivered = replies.write(cmd::ReplyKind::kData, line.view())};
}
cmd::Execution payload(cmd::Replies& replies, const Frame& frame, bool with_id) {
    cmd::FrameText text;
    if (with_id) {
        text.hex(frame.id, cmd::HexWidth::kByte);
        text.character(',');
    }
    for (const auto kByte : payload_bytes(frame)) {
        text.hex(kByte, cmd::HexWidth::kByte);
    }
    return data(replies, text);
}
void decimal(cmd::FrameText& text, std::uint64_t value) {
    constexpr std::size_t kDecimalBytes = 20;
    std::array<char, kDecimalBytes> digits{};
    const auto kResult = std::to_chars(digits.data(), std::to_address(digits.end()), value);
    text.append(std::string_view{digits.data(), kResult.ptr});
}
}
