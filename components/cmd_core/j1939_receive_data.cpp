#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "j1939_transport_internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
namespace obd2::j1939 {
bool ReceiveSession::accepts_control_source(const ControlFrame& control,
                                            bool reverse) const noexcept {
    return reverse || control.source == options_.peer_address;
}

ReceiveEvent ReceiveSession::begin_announcement(const ControlFrame& control,
                                                std::uint64_t arrival_us) {
    if (control.control == Control::kBam) {
        return control.destination == kBroadcastAddress ? begin(control, true, arrival_us)
                                                        : ReceiveEvent::kIgnored;
    }
    if (control.control == Control::kRts) {
        return control.destination == options_.local_address ? begin(control, false, arrival_us)
                                                             : ReceiveEvent::kIgnored;
    }
    return ReceiveEvent::kIgnored;
}

ReceiveEvent ReceiveSession::handle_abort(const ControlFrame& control, bool reverse,
                                          std::uint64_t arrival_us) {
    if (!reverse && control.destination != options_.local_address) {
        return ReceiveEvent::kIgnored;
    }
    if (!active() || control.pgn != pgn_) {
        return ReceiveEvent::kIgnored;
    }
    abort_receive(std::nullopt, arrival_us);
    return ReceiveEvent::kAborted;
}

ReceiveEvent ReceiveSession::control(const can::Frame& frame, std::uint64_t arrival_us) {
    const auto kControl = decode_control(frame);
    if (!kControl) {
        return ReceiveEvent::kMalformed;
    }
    const bool kReverse = accepts_reverse_control(*kControl);
    if (!accepts_control_source(*kControl, kReverse)) {
        return ReceiveEvent::kMalformed;
    }
    if (const auto kRejected = reject_announcement(*kControl, arrival_us)) {
        return *kRejected;
    }
    if (kControl->control == Control::kBam || kControl->control == Control::kRts) {
        return begin_announcement(*kControl, arrival_us);
    }
    if (kControl->control == Control::kCts) {
        return kReverse ? observe_cts(*kControl, arrival_us) : ReceiveEvent::kIgnored;
    }
    if (kControl->control == Control::kAbort) {
        return handle_abort(*kControl, kReverse, arrival_us);
    }
    return ReceiveEvent::kIgnored;
}

std::uint8_t ReceiveSession::expected_sequence() const noexcept {
    return static_cast<std::uint8_t>(received_packets_ + 1);
}

ReceiveEvent ReceiveSession::sequence_error(std::uint64_t arrival_us) {
    if (cmdt_) {
        abort_receive(kAbortUnassigned, arrival_us);
    } else {
        abort_receive(std::nullopt, arrival_us);
    }
    return ReceiveEvent::kSequenceError;
}

ReceiveEvent ReceiveSession::complete(std::uint64_t arrival_us) {
    state_ = ReceiveState::kComplete;
    deadline_.reset();
    if (cmdt_ && sends_controls() && !queue_eoma(arrival_us)) {
        return ReceiveEvent::kOverflow;
    }
    return ReceiveEvent::kComplete;
}

bool ReceiveSession::advance_block(std::uint64_t arrival_us) {
    if (cmdt_ && sends_controls()) {
        if (block_remaining_ > 0) {
            --block_remaining_;
        }
        if (block_remaining_ == 0) {
            return queue_cts(arrival_us);
        }
    }
    deadline_ = detail::add_timeout(arrival_us, detail::TimeoutMs{.value = data_timeout_ms()});
    return true;
}

ReceiveEvent ReceiveSession::append_data(const DataFrame& data, std::uint64_t arrival_us) {
    if (received_bytes_ >= buffer_size_) {
        return ReceiveEvent::kIgnored;
    }
    const auto kCount = std::min(kTransportDataBytes, buffer_size_ - received_bytes_);
    const auto kSource = std::span<const std::uint8_t>{data.data}.first(kCount);
    const auto kTarget =
        std::span<std::uint8_t>{buffer_.get(), buffer_size_}.subspan(received_bytes_, kCount);
    std::ranges::copy(kSource, kTarget.begin());
    received_bytes_ += kCount;
    ++received_packets_;
    if (options_.passive && passive_window_.remaining && *passive_window_.remaining != 0) {
        --*passive_window_.remaining;
    }
    if (received_bytes_ >= buffer_size_) {
        return complete(arrival_us);
    }
    return advance_block(arrival_us) ? ReceiveEvent::kProgress : ReceiveEvent::kOverflow;
}

std::optional<ReceiveEvent> ReceiveSession::reject_announcement(const ControlFrame& control,
                                                                std::uint64_t arrival_us) {
    if (control.control != Control::kBam && control.control != Control::kRts) {
        return std::nullopt;
    }
    if (!occupied() || control.pgn == pgn_) {
        return std::nullopt;
    }

    if (sends_controls() && control.control == Control::kRts &&
        !queue_rejection(control, arrival_us)) {
        return ReceiveEvent::kOverflow;
    }
    return ReceiveEvent::kIgnored;
}

ReceiveEvent ReceiveSession::observe_cts(const ControlFrame& control, std::uint64_t arrival_us) {
    if (!options_.passive || !cmdt_ || !active() || control.pgn != pgn_) {
        return ReceiveEvent::kIgnored;
    }
    const auto kPackets = control.parameters.at(0);
    const auto kTimeout = kPackets == 0 ? options_.timing.cts_zero_timeout_ms
                                        : options_.timing.cts_response_timeout_ms;
    if (kTimeout == 0) {
        return ReceiveEvent::kIgnored;
    }
    const auto kReceived =
        observe_cts_window(control, total_packets_, received_packets_, passive_window_);
    if (!kReceived) {
        return ReceiveEvent::kIgnored;
    }
    received_packets_ = *kReceived;
    received_bytes_ = std::size_t{received_packets_} * kTransportDataBytes;

    deadline_ = detail::add_timeout(arrival_us, detail::TimeoutMs{.value = kTimeout});
    return ReceiveEvent::kIgnored;
}

ReceiveEvent ReceiveSession::data(const can::Frame& frame, const CanIdFields& id,
                                  std::uint64_t arrival_us) {
    if (!detail::transport_frame(frame, kTransportDataPgn)) {
        return ReceiveEvent::kMalformed;
    }
    if (!active()) {
        return ReceiveEvent::kIgnored;
    }
    if (cmdt_ && sends_controls() && has_session_response()) {

        return ReceiveEvent::kIgnored;
    }
    const auto kExpectedDestination = cmdt_ ? options_.local_address : kBroadcastAddress;
    if (id.destination != kExpectedDestination) {
        return ReceiveEvent::kIgnored;
    }
    if (options_.passive && passive_window_.remaining == 0) {
        return ReceiveEvent::kIgnored;
    }

    if (frame.data.front() != expected_sequence()) {
        return sequence_error(arrival_us);
    }
    const auto kData = decode_data(frame);
    return kData ? append_data(*kData, arrival_us) : ReceiveEvent::kMalformed;
}

bool ReceiveSession::accepts_control_destination(
    const std::optional<ControlFrame>& control) const noexcept {
    if (!control) {
        return true;
    }
    if (control->control == Control::kBam) {
        return control->destination == kBroadcastAddress;
    }
    if (control->control == Control::kRts) {
        return control->destination == options_.local_address;
    }
    return true;
}

bool ReceiveSession::accepts_reverse_control(const ControlFrame& control) const noexcept {
    if (!options_.passive || !cmdt_) {
        return false;
    }
    if (control.source != options_.local_address || control.destination != options_.peer_address) {
        return false;
    }
    return control.control == Control::kCts || control.control == Control::kAbort;
}

bool ReceiveSession::accepts_data_destination(const CanIdFields& id) const noexcept {
    if (id.pgn != kTransportDataPgn) {
        return true;
    }
    const auto kExpectedDestination = cmdt_ ? options_.local_address : kBroadcastAddress;
    return id.destination == kExpectedDestination;
}

bool ReceiveSession::accepts_source(const CanIdFields& id,
                                    const std::optional<ControlFrame>& control) const noexcept {
    return id.source == options_.peer_address || (control && accepts_reverse_control(*control));
}
ReceiveEvent ReceiveSession::accept(const can::Frame& frame, std::uint64_t arrival_us) {
    const auto kId = decode_can_id(frame.id, frame.extended);
    if (!kId || frame.remote) {
        return ReceiveEvent::kIgnored;
    }
    const auto kControl = decode_control(frame);
    if (!accepts_source(*kId, kControl)) {
        return ReceiveEvent::kIgnored;
    }
    const bool kAnnouncement = detail::announcement_control(kControl);
    if (!accepts_control_destination(kControl)) {
        return ReceiveEvent::kIgnored;
    }
    if (!accepts_data_destination(*kId)) {
        return ReceiveEvent::kIgnored;
    }

    const auto kExpired = expire(arrival_us);
    if (kExpired != ReceiveEvent::kIgnored && !kAnnouncement) {
        return kExpired;
    }
    if (kId->pgn == kTransportControlPgn) {
        return control(frame, arrival_us);
    }
    if (kId->pgn == kTransportDataPgn) {
        return data(frame, *kId, arrival_us);
    }
    return ReceiveEvent::kIgnored;
}
}
