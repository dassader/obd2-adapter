#include "tp20_core/engine.hpp"

#include "tp20_core/codec.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
namespace obd2::tp20 {
namespace {
constexpr std::uint8_t kSequenceMask = 15;
constexpr std::array<std::string_view, 4> kDelivery{"NONE", "NOT_SENT", "UNKNOWN", "ACKED"};
}
void Engine::append(std::string_view value) {
    if (value.size() > output_.size() - output_size_) {

        detached_ = true;
        return;
    }
    std::ranges::copy(value, std::span{output_}.subspan(output_size_).begin());
    output_size_ += value.size();
}
void Engine::hex(std::uint64_t value, HexWidth digits) {
    const auto kWidth = static_cast<std::size_t>(digits);
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    constexpr unsigned int kBits = 4;
    std::array<char, kMaximumHexDigits> buffer{};
    if (kWidth > buffer.size()) {
        detached_ = true;
        return;
    }
    for (std::size_t digit = kWidth; digit > 0; --digit) {
        buffer.at(digit - 1) = kDigits.at(value & kSequenceMask);
        value >>= kBits;
    }
    if (value != 0) {
        detached_ = true;
        return;
    }
    append({buffer.data(), kWidth});
}
void Engine::ok() {
    append("OK\r>");
    ready_ = true;
    foreground_.reset();
    target_.reset();
}
void Engine::emit_identity(Channel& channel) {
    append(",UNIT=");
    hex(channel.unit, kByteHexDigits);
    append(",GEN=");
    hex(channel.generation, kCounterHexDigits);
}
void Engine::error(Failure failure, Channel* channel, bool rejected_payload) {
    append("ERR:");
    append(failure.name);
    append(",DETAIL=");
    append(failure.detail);
    if (channel != nullptr) {
        emit_identity(*channel);
    } else {
        append(",UNIT=NONE,GEN=NONE");
    }
    append(",PHASE=");
    append(failure.phase);
    append(",DELIVERY=");
    std::string_view delivery = "NONE";
    const bool kPayloadPhase = failure.phase == "RX" || failure.phase == "TX" ||
                               failure.phase == "ACK" || failure.phase == "HOST" ||
                               failure.phase == "ASSEMBLY";
    if (channel != nullptr && kPayloadPhase) {
        delivery = kDelivery.at(static_cast<std::size_t>(channel->delivery));
    }
    if (rejected_payload) {
        delivery = "NOT_SENT";
    }
    append(delivery);
    append(",EID=");
    if (failure.eid != 0) {
        hex(failure.eid, kCounterHexDigits);
    } else {
        append("NONE");
    }
    append(",CLEANUP=");
    append(failure.cleanup);
    if (foreground_ == CommandKind::kCloseAll || foreground_ == CommandKind::kReset) {
        append(",FAILED=");
        hex(failed_count_, kWordHexDigits);
    }
    append("\r>");
    ready_ = true;
    foreground_.reset();
    target_.reset();
}
void Engine::identity() {
    append("TP:ID,API=01,REV=04,PROTO=2.0,PROFILE=");
    append(kProfile);
    append(
        ",TIMING=PEER_A1_V1\r"
        "TP:LIMIT,MAXCH=04,MSGMAX=0FFF,RXQMAX=04,BSMAX=0F,LINEMAX=4000,ERRMAX=10,CANBITS=0B,"
        "BITRATE=0007A120\r"
        "TP:CAPS,MULTICH=1,SEGMENT=1,BLOCK_RETRY=1,RXQ=1,KEEPALIVE=1,CANCEL=1,DIALOG_END=1,HDR=1\r"
        "TP:RETRY,BLOCK=02,SETUP=00,PROBE=00,APPLICATION=00\r");
    ok();
}
std::uint32_t Engine::channel_observation() const {
    std::uint32_t result = 0;
    for (const auto& channel : channels_) {
        if (channel.state == ChannelState::kOpen || channel.state == ChannelState::kOpening) {
            ++result;
        } else if (channel.state == ChannelState::kClosing) {
            result += 1U << kClosingCountShift;
        } else if (channel.state == ChannelState::kRetired) {
            result += 1U << kRetiredCountShift;
        }
    }
    return result;
}
}
