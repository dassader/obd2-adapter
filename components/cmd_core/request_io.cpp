#include "request_io.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "transport_routes.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::cmd {
RequestIo::~RequestIo() {
    for (std::size_t index = 0; index < route_count_; ++index) {
        bus().release_route(routes_.at(index));
    }
}
std::optional<Execution> RequestIo::bind(const RequestView& request) {
    if (context_.bus == nullptr || !state_->protocol ||
        state_->protocol->preset.transport != CanTransport::kIsoTp) {
        return std::nullopt;
    }
    const auto kProposed = iso_routes(
        *state_, {.request = can::Route{.id = request.id, .extended = request.extended}});
    routes_complete_ = kProposed.complete;
    if (!routes_complete_) {
        return bus().has_companion() ? std::optional{error("BUFFER FULL")} : std::nullopt;
    }
    return claim_routes(std::span{kProposed.routes}.first(kProposed.count));
}
std::optional<Execution> RequestIo::claim_routes(std::span<const can::Route> proposed) {
    for (const auto& route : proposed) {
        const auto kResult = bus().claim_route(route);
        if (kResult != can::BusResult::kOk) {
            return error(kResult == can::BusResult::kBusy ? "BUS BUSY" : "BUFFER FULL");
        }
        routes_.at(route_count_++) = route;
    }
    return std::nullopt;
}
std::optional<Execution> RequestIo::open() {
    if (!state_->protocol || !state_->protocol->timing_configured ||
        !effective_transmit_timeout_ms(*state_) || context_.bus == nullptr ||
        context_.clock == nullptr) {
        return error("?");
    }
    bus().allow_iso_sharing(routes_complete_ && iso_routes(*state_).complete &&
                            state_->protocol->preset.transport == CanTransport::kIsoTp &&
                            !state_->protocol->preset.j1939_protocol && state_->can_auto_format);
    const auto kOptions =
        with_hardware_acceptance(state_->hardware_filter, state_->protocol->preset.receive_id_width,
                                 state_->protocol->options);
    if (!bus().compatible(kOptions)) {
        return error("BUS BUSY");
    }
    if (!bus().is_open()) {
        const auto kOpened = bus().open(kOptions);
        if (kOpened != can::BusResult::kOk) {
            return error(kOpened == can::BusResult::kBusy ? "BUS BUSY" : "CAN ERROR");
        }
    }
    bus().discard_received();
    return std::nullopt;
}
Execution RequestIo::stopped() const {
    const bool kDisconnected =
        control() != nullptr && control()->reason() == StopReason::kDisconnected;
    const auto kStatus = bus().status();
    if ((kDisconnected || !kStatus || kStatus->transmit_pending) &&
        bus().close() != can::BusResult::kOk) {
        return kDisconnected ? Execution{.kind = ReplyKind::kError, .delivered = false}
                             : error("CAN ERROR");
    }
    return kDisconnected ? Execution{.kind = ReplyKind::kError, .delivered = false}
                         : error("STOPPED");
}
Execution RequestIo::transmit_timeout(bool attempted) const {
    const auto kStatus = bus().status();

    const bool kFault = attempted || !kStatus || kStatus->bus_off || kStatus->transmit_fault;
    const auto kClosed = bus().abort_transmit();
    return error(kFault || kClosed != can::BusResult::kOk ? "CAN ERROR" : "BUS BUSY");
}
Execution RequestIo::error(std::string_view text) const {
    if (context_.search_attempt && !interrupted()) {
        return {.kind = ReplyKind::kError, .delivered = true};
    }
    return {.kind = ReplyKind::kError,
            .delivered =
                started_ ? replies_->line(text) : replies_->write(ReplyKind::kError, text)};
}
Execution RequestIo::result() const {
    if (interrupted()) {
        return stopped();
    }
    if (started_) {
        return {.kind = ReplyKind::kData, .delivered = true};
    }
    if (context_.search_attempt) {
        return {.kind = ReplyKind::kNoData, .delivered = true};
    }
    return {.kind = ReplyKind::kNoData,
            .delivered = replies_->write(ReplyKind::kNoData, "NO DATA")};
}
Execution RequestIo::silent() {
    started_ = true;
    return {.kind = ReplyKind::kData, .delivered = replies_->begin_data()};
}
std::size_t RequestIo::service_periodic() const {
    capture_pending_confirmation();
    if (context_.periodic != nullptr) {
        return context_.periodic->poll(false, context_.control);
    }
    return 0;
}
bool RequestIo::line(std::string_view text) {
    if ((!started_ && !replies_->begin_data()) || !replies_->line(text)) {
        return false;
    }
    started_ = true;
    return true;
}
std::optional<Execution> RequestIo::payload(const can::Frame& frame,
                                            std::span<const std::uint8_t> bytes,
                                            HexLineStatus status) {
    const auto kAddress = uses_address_extension(state_->addressing)
                              ? std::optional{frame.data.front()}
                              : std::nullopt;
    const auto kPrefix = assembled_prefix(frame, state_->presentation, bytes.size(), kAddress);
    if (!kPrefix) {
        return error("?");
    }
    return payload(bytes, kPrefix->view(), status);
}
std::optional<Execution> RequestIo::payload(std::span<const std::uint8_t> bytes,
                                            std::string_view prefix, HexLineStatus status) {
    if (!started_ && !replies_->begin_data()) {
        return output_failure();
    }
    started_ = true;
    switch (replies_->hex_line(bytes, {.spaces = state_->presentation.spaces,
                                       .cancellation = control(),
                                       .prefix = prefix,
                                       .status = status})) {
    case HexLineResult::kWritten:
        return std::nullopt;
    case HexLineResult::kCancelled:
        return stopped();
    case HexLineResult::kFailed:
    default:
        return output_failure();
    }
}
Execution RequestIo::output_failure() const {
    if (context_.bus != nullptr) {
        static_cast<void>(bus().close());
    }
    return {.kind = ReplyKind::kError, .delivered = false};
}
}
