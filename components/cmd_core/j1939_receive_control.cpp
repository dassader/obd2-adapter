#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "j1939_transport_internal.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>
namespace obd2::j1939 {
void ReceiveSession::PendingControlDeleter::operator()(PendingControl* control) const {
    std::destroy_at(control);

    std::free(control);
}

SessionAddress ReceiveSession::response_address() const {
    return {.priority = detail::kDefaultResponsePriority,
            .source = options_.local_address,
            .destination = options_.peer_address};
}

std::uint32_t ReceiveSession::data_timeout_ms() const noexcept {
    return cmdt_ ? options_.timing.directed_data_timeout_ms : options_.timing.bam_timeout_ms;
}

bool ReceiveSession::enqueue_response(can::Frame frame, const ResponsePolicy& policy) {
    if (!response_ && !response_awaiting_confirmation_ && !response_taken_ && !pending_controls_) {
        response_ = frame;
        response_deadline_ = policy.deadline;
        response_advances_deadline_ = policy.advances_deadline;
        response_affects_session_ = policy.affects_session;
        response_awaiting_confirmation_ = true;
        response_taken_ = false;
        return true;
    }
    void* const kStorage = allocate_(sizeof(PendingControl));
    if (kStorage == nullptr) {
        return false;
    }
    OwnedPendingControl node{
        std::construct_at(static_cast<PendingControl*>(kStorage),
                          PendingControl{.frame = frame, .policy = policy, .next = nullptr})};
    OwnedPendingControl* link = &pending_controls_;
    while (*link) {
        link = &(*link)->next;
    }
    *link = std::move(node);
    return true;
}

bool ReceiveSession::queue_cts(std::uint64_t at_us) {
    const auto kRemaining = static_cast<std::uint16_t>(total_packets_ - received_packets_);
    auto packets = std::min<std::uint16_t>(kRemaining, options_.max_packets_per_cts);
    packets = std::min<std::uint16_t>(packets, peer_max_packets_);
    const std::array<std::uint8_t, 4> kParameters{static_cast<std::uint8_t>(packets),
                                                  static_cast<std::uint8_t>(received_packets_ + 1),
                                                  detail::kReservedByte, detail::kReservedByte};
    const auto kFrame = encode_control(Control::kCts, response_address(), pgn_, kParameters);
    if (!kFrame ||
        !enqueue_response(*kFrame,
                          {.deadline = detail::add_timeout(
                               at_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms}),
                           .advances_deadline = true,
                           .affects_session = true})) {
        return false;
    }
    block_remaining_ = packets;
    deadline_ = detail::add_timeout(
        at_us, detail::TimeoutMs{.value = options_.timing.cts_response_timeout_ms});
    return true;
}

bool ReceiveSession::queue_eoma(std::uint64_t at_us) {
    const std::array<std::uint8_t, 4> kParameters{
        static_cast<std::uint8_t>(buffer_size_ & detail::kByteMask),
        static_cast<std::uint8_t>((buffer_size_ >> detail::kBitsPerByte) & detail::kByteMask),
        static_cast<std::uint8_t>(total_packets_), detail::kReservedByte};
    const auto kFrame =
        encode_control(Control::kEndOfMessageAck, response_address(), pgn_, kParameters);
    return kFrame &&
           enqueue_response(*kFrame,
                            {.deadline = detail::add_timeout(
                                 at_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms}),
                             .advances_deadline = false,
                             .affects_session = true});
}

void ReceiveSession::queue_abort(const AbortTrigger& trigger) {
    const std::array<std::uint8_t, 4> kParameters{trigger.reason, detail::kReservedByte,
                                                  detail::kReservedByte, detail::kReservedByte};
    const auto kFrame = encode_control(Control::kAbort, response_address(), pgn_, kParameters);
    if (kFrame) {
        (void)enqueue_response(
            *kFrame, {.deadline = detail::add_timeout(
                          trigger.at_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms}),
                      .advances_deadline = false,
                      .affects_session = false});
    }
}

bool ReceiveSession::queue_rejection(const ControlFrame& requested, std::uint64_t arrival_us) {
    const std::array<std::uint8_t, kControlParameterCount> kParameters{
        kAbortBusy, detail::kReservedByte, detail::kReservedByte, detail::kReservedByte};
    const SessionAddress kAddress{.priority = detail::kDefaultResponsePriority,
                                  .source = options_.local_address,
                                  .destination = options_.peer_address};
    const auto kFrame = encode_control(Control::kAbort, kAddress, requested.pgn, kParameters);
    if (!kFrame) {
        return false;
    }
    return enqueue_response(
        *kFrame, {.deadline = detail::add_timeout(
                      arrival_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms}),
                  .advances_deadline = false,
                  .affects_session = false});
}

void ReceiveSession::clear_pending_controls() {
    while (pending_controls_) {
        auto next = std::move(pending_controls_->next);
        pending_controls_ = std::move(next);
    }
}

void ReceiveSession::clear_session_responses() {

    if (response_affects_session_) {
        response_.reset();
        response_deadline_.reset();
        response_awaiting_confirmation_ = false;
        response_taken_ = false;
        response_advances_deadline_ = false;
        response_affects_session_ = false;
    }
    OwnedPendingControl* link = &pending_controls_;
    while (*link) {
        if (!(*link)->policy.affects_session) {
            link = &(*link)->next;
            continue;
        }
        OwnedPendingControl removed = std::move(*link);
        *link = std::move(removed->next);
    }
}
}
