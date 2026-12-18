#include "can_core/cancellation.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/replies.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
namespace obd2::cmd {
namespace {
constexpr std::size_t kHexChunkBytes = 16;
bool cancelled(can::Cancellation* cancellation) {
    return cancellation != nullptr && cancellation->stop_requested();
}
bool write_tail(Output& output, bool spaces, HexLineStatus status) {
    return (!spaces || write_text(output, " ")) &&
           (status == HexLineStatus::kComplete || write_text(output, "<DATA ERROR"));
}
FrameText chunk_text(std::span<const std::uint8_t> bytes, bool spaces, bool& first) {
    FrameText text;
    for (const auto kByte : bytes) {
        if (spaces && !first) {
            text.character(' ');
        }
        text.hex(kByte, HexWidth::kByte);
        first = false;
    }
    return text;
}
bool write_chunks(Output& output, std::span<const std::uint8_t> bytes,
                  const HexLineOptions& options, bool& first) {
    while (!bytes.empty() && !cancelled(options.cancellation)) {
        const auto kSize = std::min(bytes.size(), kHexChunkBytes);
        const auto kText = chunk_text(bytes.first(kSize), options.spaces, first);
        if (!write_text(output, kText.view())) {
            return false;
        }
        bytes = bytes.subspan(kSize);
    }
    return true;
}

}
HexLineResult Replies::hex_line(std::span<const std::uint8_t> bytes,
                                const HexLineOptions& options) const {
    const bool kPrefixWritten = !options.prefix.empty() && !cancelled(options.cancellation);
    if (kPrefixWritten && !write_text(*output_, options.prefix)) {
        return HexLineResult::kFailed;
    }
    bool first = true;
    if (!write_chunks(*output_, bytes, options, first)) {
        return HexLineResult::kFailed;
    }
    const bool kCancelled = cancelled(options.cancellation);
    if (!kCancelled && !write_tail(*output_, options.spaces && !first, options.status)) {
        return HexLineResult::kFailed;
    }
    return finish_hex_line(kCancelled, !first || kPrefixWritten);
}
HexLineResult Replies::finish_hex_line(bool was_cancelled, bool wrote_output) const {
    if ((!was_cancelled || wrote_output) && (!ending() || !output_->flush())) {
        return HexLineResult::kFailed;
    }
    return was_cancelled ? HexLineResult::kCancelled : HexLineResult::kWritten;
}
}
