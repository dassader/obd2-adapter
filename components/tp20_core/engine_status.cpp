#include "can_core/bus.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::tp20 {
namespace {
constexpr std::array<std::string_view, 4> kWire{"NONE", "CONFIRMED", "UNCONFIRMED", "PEER"};
constexpr std::array<std::string_view, 4> kDelivery{"NONE", "NOT_SENT", "UNKNOWN", "ACKED"};
constexpr std::array<std::string_view, 5> kStates{"ABSENT", "OPENING", "OPEN", "CLOSING",
                                                  "RETIRED"};
constexpr std::array<std::string_view, 4> kTxStates{"IDLE", "SENDING", "WAIT_ACK", "REPLAY"};
constexpr std::array<std::string_view, 16> kTimerNames{
    "OPEN_TOTAL",  "SETUP",    "PARAM",      "TX_GAP",       "ACK",   "TX_TOTAL",
    "RX_PROGRESS", "RX_TOTAL", "CONTROL",    "TEST",         "CLOSE", "DRIVER_TX",
    "BARRIER",     "HOST_RX",  "IDLE_PROBE", "CLEANUP_TOTAL"};
}
void Engine::close_record(Channel& channel) {
    append("TP:CLOSE");
    emit_identity(channel);
    append(bus_fault_ ? ",LOCAL=FAULT,WIRE=" : ",LOCAL=CLOSED,WIRE=");
    append(kWire.at(static_cast<std::size_t>(channel.wire)));
    append(",DROPPED=");
    hex(channel.queue_size + channel.dropped, kWordHexDigits);
    append(",PARTIAL=");
    hex(channel.partial, kWordHexDigits);
    append(",ERROR=");
    append(channel.cause.name);
    append("\r");
}
void Engine::emit_parameters(const Parameters& parameters) {
    for (const auto kByte : parameters.encoded()) {
        hex(kByte, kByteHexDigits);
    }
}
void Engine::emit_channel_state(Channel& channel) {
    append("TP:CH");
    emit_identity(channel);
    append(",STATE=");
    append(kStates.at(static_cast<std::size_t>(channel.state)));
    append(",TXSTATE=");
    append(kTxStates.at(static_cast<std::size_t>(channel.tx_state)));
    append(channel.assembling ? ",RXSTATE=ASSEMBLING" : ",RXSTATE=IDLE");
    append(channel.probe ? ",TESTSTATE=WAIT_A1" : ",TESTSTATE=IDLE");
    append(channel.dialog ? ",DIALOG=OPEN" : ",DIALOG=IDLE");
    append(",WAIT_REPLY=");
    hex(channel.wait_reply ? 1 : 0, HexWidth::kNibble);
    append(",TX=");
    if (channel.tx != 0) {
        hex(channel.tx, kIdentifierHexDigits);
    } else {
        append("NONE");
    }
    append(",RX=");
    hex(channel.rx, kIdentifierHexDigits);
}
void Engine::emit_context(Channel& channel, std::uint64_t now) {
    emit_channel_state(channel);
    append(",TXSEQ=");
    hex(channel.tx_sequence, kByteHexDigits);
    append(",RXSEQ=");
    hex(channel.rx_sequence, kByteHexDigits);
    append(",RXQ=");
    hex(channel.queue_size, kWordHexDigits);
    append(",TXN=");
    hex(channel.transaction, kCounterHexDigits);
    append(",DELIVERY=");
    append(kDelivery.at(static_cast<std::size_t>(channel.delivery)));
    append(",RETRY=");
    hex(channel.retries, kByteHexDigits);
    append(",CAUSE=");
    if (channel.cause.eid != 0) {
        hex(channel.cause.eid, kCounterHexDigits);
    } else {
        append("NONE");
    }
    append("\rTP:PARAM");
    emit_identity(channel);
    append(",LOCAL=");
    emit_parameters(channel.local);
    append(",PEER=");
    if (channel.peer_valid) {
        emit_parameters(channel.peer);
    } else {
        append("NONE");
    }
    append("\r");
    emit_timers(channel, now);
    emit_partial(channel);
}
void Engine::emit_configuration() {
    append("TP:CFG,PARAM=");
    hex(local_.block_size(), kByteHexDigits);
    hex(local_.t1_code(), kByteHexDigits);
    hex(local_.t3_code(), kByteHexDigits);
    append(",TO=");
    hex(host_wait_, kWordHexDigits);
    append(",K=");
    hex(probe_period_, kWordHexDigits);
    append(",SEL=");
    if (selection_) {
        hex(*selection_, kByteHexDigits);
    } else {
        append("NONE");
    }
    append(",BUS=");
    std::string_view bus_state = "FREE\r";
    if (managed_) {
        bus_state = "MANAGED\r";
    }
    if (bus_fault_) {
        bus_state = "FAULT\r";
    }
    append(bus_state);
}
void Engine::status() {
    emit_configuration();
    const auto kNow = clock_->now_us();
    for (unsigned int unit = 1; unit <= kMaximumUnit; ++unit) {
        if (auto* channel = find(static_cast<std::uint8_t>(unit)); channel != nullptr) {
            emit_context(*channel, kNow);
        }
    }
    for (std::size_t position = 0; position < error_count_; ++position) {
        const auto& record = errors_.at((error_head_ + position) % errors_.size());
        emit_error_record(record);
    }
    append("TP:ERRLOG,COUNT=");
    hex(error_count_, kWordHexDigits);
    append(",LOST=");
    hex(error_lost_, kCounterHexDigits);
    append("\rTP:LASTERR,EID=");
    if (next_error_ != 0 && error_count_ != 0) {
        hex(next_error_, kCounterHexDigits);
    } else {
        append("NONE");
    }
    append("\r");
    ok();
}
void Engine::emit_timers(Channel& channel, std::uint64_t now) {
    for (std::size_t timer = 0; timer < channel.timers.size(); ++timer) {
        const auto kDeadline = timer_snapshot(channel, static_cast<Timer>(timer));
        append("TP:TIMER");
        emit_identity(channel);
        append(",NAME=");
        append(kTimerNames.at(timer));
        append(",LIMIT_US=");
        if (kDeadline.limit) {
            hex(*kDeadline.limit, kTimeHexDigits);
        } else {
            append("NONE");
        }
        append(",LEFT_US=");
        if (kDeadline.end) {
            hex(*kDeadline.end > now ? *kDeadline.end - now : 0, kTimeHexDigits);
        } else {
            append("NONE");
        }
        append("\r");
    }
}
void Engine::emit_partial(Channel& channel) {
    append("TP:PARTIAL");
    emit_identity(channel);
    append(",HDR=");
    if (channel.assembling) {
        for (auto byte : channel.assembly.header) {
            hex(byte, kByteHexDigits);
        }
    } else {
        append("NONE");
    }
    append(",DECLARED=");
    if (channel.assembling) {
        hex(channel.assembly.length, kWordHexDigits);
    } else {
        append("NONE");
    }
    append(",RECEIVED=");
    hex(channel.received, kWordHexDigits);
    append(",RAW=");
    if (channel.received == 0) {
        append("NONE");
    }
    for (std::size_t offset = 0; offset < std::min<std::size_t>(channel.received, kEvidenceBytes);
         ++offset) {
        hex(channel.assembly.bytes.at(offset), kByteHexDigits);
    }
    append(channel.received > kEvidenceBytes ? ",TRUNCATED=1\r" : ",TRUNCATED=0\r");
}
void Engine::emit_error_record(const ErrorRecord& record) {
    append("TP:ERR,EID=");
    hex(record.failure.eid, kCounterHexDigits);
    append(",UNIT=");
    hex(record.unit, kByteHexDigits);
    append(",GEN=");
    hex(record.generation, kCounterHexDigits);
    append(",NAME=");
    append(record.failure.name);
    append(",DETAIL=");
    append(record.failure.detail);
    append(",PHASE=");
    append(record.failure.phase);
    append(",DELIVERY=");
    append(kDelivery.at(static_cast<std::size_t>(record.delivery)));
    append(",CANID=");
    if (record.frame) {
        hex(record.frame->id, kIdentifierHexDigits);
    } else {
        append("NONE");
    }
    append(",RAW=");
    if (record.raw_size == 0) {
        append("NONE");
    }
    for (const auto kByte : std::span{record.raw}.first(record.raw_size)) {
        hex(kByte, kByteHexDigits);
    }
    append(record.truncated ? ",TRUNCATED=1,CLEANUP=" : ",TRUNCATED=0,CLEANUP=");
    append(record.failure.cleanup);
    append("\r");
}
Deadline Engine::timer_snapshot(const Channel& channel, Timer timer) const {
    auto deadline = channel.timers.at(static_cast<std::size_t>(timer));
    constexpr std::uint64_t kMicrosPerMs = 1000;
    if (timer == Timer::kHost && !deadline.end) {
        deadline.limit = std::uint64_t{host_wait_} * kMicrosPerMs;
    }
    if (timer != Timer::kProbe) {
        return deadline;
    }
    deadline.limit.reset();
    deadline.end.reset();
    if (probe_period_ != 0) {
        const auto kDuration = std::uint64_t{probe_period_} * kMicrosPerMs;
        deadline.limit = kDuration;
        if (channel.state == ChannelState::kOpen &&
            channel.last_activity <= std::numeric_limits<std::uint64_t>::max() - kDuration) {
            deadline.end = channel.last_activity + kDuration;
        }
    }

    return deadline;
}
}
