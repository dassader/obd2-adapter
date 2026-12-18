#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/timing.hpp"
#include "can_responses.hpp"
#include "cmd_core/adaptive_timing.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/pci.hpp"
#include "request_internal.hpp"
#include "request_io.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
namespace obd2::cmd::request {
std::string_view receive_error(can::BusResult result) {
    return result == can::BusResult::kOverflow ? "BUFFER FULL" : "CAN ERROR";
}

std::uint64_t arrival_time(const can::Frame& frame, const can::Clock& clock) {
    return frame.received_us == 0 ? clock.now_us() : frame.received_us;
}

std::optional<std::uint64_t> response_deadline(std::uint64_t at, std::uint64_t timeout_us) {
    if (timeout_us == 0) {
        return std::nullopt;
    }
    return at + std::min(timeout_us, std::numeric_limits<std::uint64_t>::max() - at);
}

bool response_pending(const can::Frame& frame, const State& state) {

    if (j1939_protocol_selected(state)) {
        return false;
    }
    constexpr std::uint8_t kNegativeResponse = 0x7F;
    constexpr std::uint8_t kResponsePending = 0x78;
    constexpr std::uint8_t kNegativeResponseSize = 3;
    const auto kPci = isotp::decode(frame, uses_address_extension(state.addressing));
    return kPci && kPci->kind == isotp::Kind::kSingle && kPci->data_size == kNegativeResponseSize &&
           frame.data.at(kPci->data_offset) == kNegativeResponse &&
           frame.data.at(kPci->data_offset + kNegativeResponseSize - 1) == kResponsePending;
}

std::uint64_t next_response_timeout(const State& state, bool pending) {
    const auto kConfigured = effective_response_timeout_us(state);

    constexpr std::uint64_t kPendingTimeoutUs = 6000000;

    return pending && kConfigured != 0 ? std::max(kPendingTimeoutUs, kConfigured) : kConfigured;
}

bool response_flow_control(const can::Frame& frame, const State& state) {
    if (j1939_protocol_selected(state)) {
        return false;
    }
    const auto kPci = isotp::decode(frame, uses_address_extension(state.addressing));
    return kPci && kPci->kind == isotp::Kind::kFlow;
}

bool expired(const std::optional<std::uint64_t>& deadline, std::uint64_t now) {
    return deadline && now >= *deadline;
}

bool after_deadline(const std::optional<std::uint64_t>& deadline, std::uint64_t arrival) {
    return deadline && arrival > *deadline;
}

std::optional<std::uint64_t> earlier(const std::optional<std::uint64_t>& left,
                                     const std::optional<std::uint64_t>& right) {
    if (!left) {
        return right;
    }
    if (!right) {
        return left;
    }
    return std::min(*left, *right);
}

std::optional<std::uint64_t> next_receive_deadline(const CanResponses& responses,
                                                   std::optional<std::uint64_t> response) {
    const auto kTransport = responses.deadline();

    return responses.iso_assembly_pending() && kTransport ? kTransport
                                                          : earlier(kTransport, response);
}

bool response_arrived_late(const CanResponses& responses,
                           const std::optional<std::uint64_t>& deadline, std::uint64_t arrival) {
    return !responses.iso_assembly_pending() && after_deadline(deadline, arrival);
}

bool completed(const std::optional<std::uint8_t>& remaining) {
    return remaining && *remaining == 0;
}

bool waits_for_responses(const State& state, std::optional<std::uint8_t> maximum) {

    return state.response_wait && maximum != 0;
}

ReceiveState CanTransaction::begin_receive(std::optional<std::uint8_t> maximum,
                                           AdaptiveContext context) {

    const auto kConfirmed = state_->confirm_transmit ? io_.confirmed_transmit_time() : std::nullopt;
    if (j1939_protocol_selected(*state_)) {
        context.mode = AdaptiveTiming::kOff;
    }
    if (state_->protocol) {
        context.protocol = static_cast<std::uint8_t>(state_->protocol->preset.id);
        context.bitrate = can::rounded_bitrate(state_->protocol->options.timing);
    }
    const auto kStarted = kConfirmed.value_or(io_.clock().now_us());
    return {.deadline = response_deadline(kStarted, context.maximum_us),
            .remaining = maximum,
            .adaptive_timeout_us = adaptive_->begin(context),
            .observation = AdaptiveObservation{kStarted}};
}

std::optional<Execution> CanTransaction::handle_receive_timeout(ReceiveState& received) {

    const auto kNow = io_.clock().now_us();
    if (const auto kFailed = responses_.expire(kNow)) {
        return kFailed;
    }
    if (responses_.iso_assembly_pending() && responses_.deadline()) {
        return std::nullopt;
    }
    if (!expired(received.deadline, kNow)) {
        return std::nullopt;
    }
    return finish_receive(received);
}

Execution CanTransaction::finish_receive(const ReceiveState& received) {
    const auto kSample = received.observation.sample();
    if (received.completed_response && kSample && !responses_.transport_pending()) {
        adaptive_->record(*kSample);
    }
    return io_.result();
}
}
