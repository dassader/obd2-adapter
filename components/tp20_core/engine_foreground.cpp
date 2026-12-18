#include "engine_internal.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
namespace obd2::tp20 {
namespace {
constexpr std::uint64_t kMicrosPerMs = 1000;
}
void Engine::finish_foreground() {
    const auto kForeground = foreground_;
    if (!kForeground || ready_) {
        return;
    }
    auto* channel = target_ ? find(*target_) : nullptr;
    if (*kForeground == CommandKind::kClose || *kForeground == CommandKind::kCloseAll ||
        *kForeground == CommandKind::kReset) {
        finish_release();
        return;
    }
    if (channel == nullptr) {
        return;
    }
    if (channel->state == ChannelState::kRetired) {
        finish_retired(*channel, *kForeground);
        return;
    }
    finish_active(*channel, *kForeground);
}
void Engine::finish_active(Channel& channel, CommandKind kind) {
    if (kind == CommandKind::kOpen && channel.state == ChannelState::kOpen) {
        selection_ = channel.unit;
        append("TP:OPEN");
        emit_identity(channel);
        append(",TX=");
        hex(channel.tx, kIdentifierHexDigits);
        append(",RX=");
        hex(channel.rx, kIdentifierHexDigits);
        append(",REUSED=0\r");
        ok();
    } else if (kind == CommandKind::kProbe && !channel.probe) {
        append("TP:ALIVE");
        emit_identity(channel);
        append("\r");
        ok();
    } else {
        finish_payload(channel, kind);
    }
}
void Engine::finish_release() {
    if (std::ranges::any_of(channels_, [](const Channel& item) {
            return item.release && item.state != ChannelState::kRetired &&
                   item.state != ChannelState::kAbsent;
        })) {
        return;
    }
    const auto kCount = release_contexts();
    if (kCount == 0) {
        append("TP:CLOSE,COUNT=0000\r");
    }
    if (resetting_) {
        append("TP:RESET\r");
        resetting_ = false;
    }
    if (bus_fault_ && aggregate_failure_.name == "NONE") {
        aggregate_failure_ = {.name = "CAN", .detail = "RESTORE", .phase = "DRIVER"};
        ++failed_count_;
    }
    if (aggregate_failure_.name != "NONE") {
        error(aggregate_failure_);
    } else {
        ok();
    }
}
void Engine::aggregate_close_error(const Channel& channel) {
    if (channel.cause.name != "NONE") {
        ++failed_count_;
        if (aggregate_failure_.name == "NONE") {
            aggregate_failure_ = channel.cause;
        }
    }
}
std::size_t Engine::release_contexts() {
    std::size_t count = 0;
    for (unsigned int unit = 1; unit <= kMaximumUnit; ++unit) {
        auto* item = find(static_cast<std::uint8_t>(unit));
        if (item == nullptr || !item->release) {
            continue;
        }
        close_record(*item);
        ++count;
        aggregate_close_error(*item);

        std::destroy_at(item);
        std::construct_at(item);
    }

    return count;
}
void Engine::finish_payload(Channel& channel, CommandKind kind) {
    if ((kind == CommandKind::kSend || kind == CommandKind::kExchange) &&
        channel.delivery == Delivery::kAcked) {
        if (kind == CommandKind::kSend) {
            append("TP:TX");
            emit_identity(channel);
            append(",TXN=");
            hex(channel.transaction, kCounterHexDigits);
            append(",DELIVERY=ACKED\r");
            ok();
        } else if (channel.queue_size != 0) {
            emit_message(channel);
        } else if (!channel.timers.at(detail::timer_index(Timer::kHost)).end) {
            arm(channel, Timer::kHost, std::uint64_t{host_wait_} * kMicrosPerMs, clock_->now_us());
        }
    } else if (kind == CommandKind::kReceive && channel.queue_size != 0) {
        emit_message(channel);
    }
}
void Engine::finish_retired(Channel& channel, CommandKind kind) {

    if (kind == CommandKind::kReceive && channel.queue_size != 0) {
        emit_message(channel);
    } else {
        error(channel.cause, &channel);
    }
}
}
