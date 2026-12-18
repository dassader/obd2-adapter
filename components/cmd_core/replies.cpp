#include "cmd_core/replies.hpp"

#include "cmd_core/output.hpp"
#include "cmd_core/state.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <string_view>
#include <system_error>

namespace obd2::cmd {

bool Replies::write(ReplyKind kind, std::string_view text) {
    const bool kOk = kind == ReplyKind::kOk;
    const bool kSkip =
        batched_ && kOk &&
        (format_ == BatchFormat::kSuppress || (format_ == BatchFormat::kCoalesce && previous_ok_));
    previous_ok_ = kOk;
    if (kSkip) {
        return true;
    }
    if (!separator()) {
        return false;
    }
    printed_ = true;
    previous_linefeeds_ = state_->linefeeds;
    return write_text(*output_, text) && ending() && output_->flush();
}

bool Replies::begin_data() {
    previous_ok_ = false;
    if (!separator()) {
        return false;
    }
    printed_ = true;
    previous_linefeeds_ = state_->linefeeds;
    return true;
}

bool Replies::line(std::string_view text) const {
    return write_text(*output_, text) && ending() && output_->flush();
}

bool Replies::decimal(std::uint32_t value) {
    constexpr std::size_t kDigits = std::numeric_limits<std::uint32_t>::digits10 + 1;
    std::array<char, kDigits> buffer{};
    const auto kConverted = std::to_chars(buffer.data(), std::to_address(buffer.end()), value);
    if (kConverted.ec != std::errc{}) {
        return false;
    }
    const auto kLength = static_cast<std::size_t>(std::distance(buffer.data(), kConverted.ptr));
    return write(ReplyKind::kData, std::string_view{buffer.data(), kLength});
}

bool Replies::finish() const {
    return ending() && write_text(*output_, ">") && output_->flush();
}

bool Replies::separator() const {

    return !batched_ || !printed_ || write_text(*output_, previous_linefeeds_ ? "\r\n|" : "\r|");
}

bool Replies::ending() const {
    return write_text(*output_, state_->linefeeds ? "\r\n" : "\r");
}
}
