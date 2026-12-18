#include "request_sender.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/j1939_request.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "request_io.hpp"
#include "segmented_iso.hpp"
#include "segmented_j1939.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
namespace obd2::cmd {
namespace {
constexpr std::uint32_t kDefaultRawSeparationUs = 1000;
bool generate_pci(const State& state) {
    return state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp &&
           !state.protocol->preset.j1939_protocol && state.can_auto_format;
}
std::size_t capacity(const State& state) {
    if (j1939_protocol_selected(state)) {

        return can::kMaximumDataLength;
    }
    return can::kMaximumDataLength - static_cast<std::size_t>(generate_pci(state)) -
           static_cast<std::size_t>(uses_address_extension(state.addressing));
}
std::optional<can::Frame> encoded_chunk(const RequestView& request, const State& state,
                                        std::size_t offset) {
    auto chunk = request_chunk(request, offset, capacity(state));
    if (!chunk || !state.protocol) {
        return std::nullopt;
    }
    if (j1939_protocol_selected(state)) {

        j1939::order_request_bytes(std::span{chunk->data}.first(chunk->dlc),
                                   state.j1939_at_data_order);
    }
    const CanAddressing kAddressing =
        j1939_protocol_selected(state) ? CanAddressing{} : state.addressing;
    return addressed_request(*chunk, kAddressing, generate_pci(state),
                             state.protocol->preset.variable_dlc);
}
std::uint64_t next_at(std::uint64_t completed_us, std::uint32_t separation_us) {
    constexpr auto kMaximum = std::numeric_limits<std::uint64_t>::max();
    const auto kRemaining = kMaximum - completed_us;
    return completed_us + (separation_us > kRemaining ? kRemaining : separation_us);
}
std::optional<Execution> wait_separation(RequestIo& io, std::optional<std::uint64_t> completed_us,
                                         std::uint32_t separation_us) {
    if (!completed_us || separation_us == 0) {
        return std::nullopt;
    }
    return io.wait_until(next_at(*completed_us, separation_us));
}
std::optional<Execution> send_frames(const RequestView& request, const State& state,
                                     RequestIo& io) {
    const auto kCapacity = capacity(state);
    const auto kGap = state.separation_time_us.value_or(kDefaultRawSeparationUs);
    std::size_t offset = 0;
    std::optional<std::uint64_t> completed_us;
    while (offset < request_size(request)) {
        if (const auto kFailed = wait_separation(io, completed_us, kGap)) {
            return kFailed;
        }
        const auto kFrame = encoded_chunk(request, state, offset);
        if (!kFrame) {
            return io.error("?");
        }
        offset += std::min(kCapacity, request_size(request) - offset);

        const bool kConfirm = offset < request_size(request) || state.confirm_transmit;
        if (const auto kFailed = io.send(*kFrame, kConfirm)) {
            return kFailed;
        }

        completed_us = io.confirmed_transmit_time().value_or(io.clock().now_us());
    }
    return std::nullopt;
}
}
bool request_supported(const RequestView& request, const State& state, bool can_wait) {
    if (!state.protocol) {
        return false;
    }
    if (j1939_protocol_selected(state)) {
        const auto kSize = request_size(request);
        return kSize != 0 &&
               (kSize <= can::kMaximumDataLength ||
                (state.transmit_segmentation && can_wait && segmented_j1939_options(request)));
    }
    if (request.hex_data.empty() && generate_pci(state)) {
        return false;
    }
    if (request_size(request) <= capacity(state)) {
        return true;
    }
    return state.transmit_segmentation && can_wait &&
           (state.protocol->preset.transport == CanTransport::kRaw || !state.can_auto_format ||
            segmented_iso_options(request, state).has_value());
}
std::optional<Execution> send_request(const RequestView& request, const State& state,
                                      RequestIo& io) {
    if (!state.protocol || !request_supported(request, state, io.can_wait())) {
        return io.error("?");
    }
    const PeriodicTransmitPause kPause{io.periodic()};
    if (request.hex_data.empty()) {
        const auto kFrame =
            addressed_request({.id = request.id, .extended = request.extended}, state.addressing,
                              false, state.protocol->preset.variable_dlc);
        return kFrame ? io.send(*kFrame, state.confirm_transmit) : io.error("?");
    }
    if (j1939_protocol_selected(state) && request_size(request) > can::kMaximumDataLength) {
        return send_segmented_j1939(request, state, io);
    }
    if (request_size(request) > capacity(state) &&
        state.protocol->preset.transport == CanTransport::kIsoTp && state.can_auto_format) {
        return send_segmented_iso(request, state, io);
    }
    return send_frames(request, state, io);
}

}
