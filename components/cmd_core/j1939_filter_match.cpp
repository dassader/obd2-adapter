#include "can_core/bus.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>

namespace obd2::j1939 {
namespace {
constexpr unsigned int kBitsPerByte = 8;
constexpr unsigned int kHighByteShift = 16;
constexpr std::size_t kAckPgnLowByte = 5;
constexpr std::size_t kAckPgnMiddleByte = 6;
constexpr std::size_t kAckPgnHighByte = 7;
constexpr std::size_t kTotalPacketsParameter = 2;
constexpr std::size_t kMaximumPacketsParameter = 3;
}
bool PgnFilterBank::match_direct(const CanIdFields& frame) const noexcept {
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (match_pgn_filter(node->filter, frame) == MatchResult::kPass) {
            return true;
        }
    }
    return false;
}

bool PgnFilterBank::match_ack(const can::Frame& frame) const {
    if (frame.dlc != can::kMaximumDataLength) {
        return false;
    }

    const auto kPgn = canonical_pgn(
        (static_cast<std::uint32_t>(frame.data.at(kAckPgnHighByte)) << kHighByteShift) |
        (static_cast<std::uint32_t>(frame.data.at(kAckPgnMiddleByte)) << kBitsPerByte) |
        static_cast<std::uint32_t>(frame.data.at(kAckPgnLowByte)));
    bool matched = false;
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {

        if (node->filter.pgn == kPgn) {
            matched = true;
        }
    }
    return matched;
}

bool PgnFilterBank::track_announcement(const ControlFrame& frame) {
    const auto kTotal = frame.parameters.at(kTotalPacketsParameter);
    const ContextKey kKey{
        .pgn = frame.pgn, .source = frame.source, .destination = frame.destination};
    auto* const kContext = ensure_context(kKey, kTotal);
    if (kContext == nullptr) {
        return false;
    }
    kContext->window.maximum_packets = frame.parameters.at(kMaximumPacketsParameter);
    return true;
}
bool PgnFilterBank::match_announcement(const ControlFrame& frame) {
    const bool kStartsTransport = valid_announcement(frame);
    bool matched = false;
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (node->filter.pgn != frame.pgn || !target_matches(node->filter, frame.destination)) {
            continue;
        }
        if (kStartsTransport && !track_announcement(frame)) {
            return false;
        }
        matched = true;
    }
    return matched;
}

bool PgnFilterBank::match_abort(const ControlFrame& frame) {
    bool matched = false;
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (node->filter.pgn == frame.pgn) {
            matched = true;
        }
    }

    remove_contexts({.pgn = frame.pgn, .source = frame.source, .destination = frame.destination},
                    true);
    return matched;
}

void PgnFilterBank::clear_eoma(const ControlFrame& frame) {

    remove_contexts({.pgn = frame.pgn, .source = frame.destination, .destination = frame.source},
                    false);
}

void PgnFilterBank::observe_cts(const ControlFrame& frame) {
    const ContextKey kReverse{
        .pgn = frame.pgn, .source = frame.destination, .destination = frame.source};
    auto* const kContext = find_context_by_addresses(kReverse);
    if (kContext == nullptr || kContext->key.pgn != frame.pgn ||
        kContext->key.destination == kBroadcastAddress) {
        return;
    }
    const auto kReceived =
        observe_cts_window(frame, kContext->total, kContext->received, kContext->window);
    if (kReceived) {
        kContext->received = *kReceived;
    }
}

bool PgnFilterBank::match_control(const can::Frame& frame) {
    const auto kControl = decode_control(frame);
    if (!kControl) {
        return false;
    }
    switch (kControl->control) {
    case Control::kBam:
    case Control::kRts:
        return match_announcement(*kControl);
    case Control::kAbort:
        return match_abort(*kControl);
    case Control::kEndOfMessageAck:
        clear_eoma(*kControl);
        return false;
    case Control::kCts:
        observe_cts(*kControl);
        return false;
    default:

        return false;
    }
}

bool PgnFilterBank::match_data(const can::Frame& frame, const CanIdFields& id) {
    if (!can::valid_frame(frame) || frame.dlc != can::kMaximumDataLength) {
        return false;
    }
    if (!endpoint_accepts_data(id)) {
        return false;
    }

    if (endpoint_sequence_error(id, frame.data.front())) {
        remove_endpoint_contexts(id);
        return false;
    }
    return advance_endpoint_contexts(id);
}

bool PgnFilterBank::matches(const can::Frame& frame) {
    if (!head_ || frame.remote) {
        return false;
    }
    const auto kId = decode_can_id(frame.id, frame.extended);
    if (!kId) {
        return false;
    }
    if (kId->pgn == kTransportControlPgn) {
        return match_control(frame);
    }
    if (kId->pgn == kTransportDataPgn) {
        return match_data(frame, *kId);
    }
    if (kId->pgn == kAcknowledgementPgn) {
        return match_ack(frame);
    }
    return match_direct(*kId);
}
}
