#include "segmented_iso.hpp"

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/transmitter.hpp"
#include "request_io.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::cmd {
namespace {
constexpr std::uint32_t kReplyOffset = 8;
constexpr std::uint32_t kFunctional11 = 0x7DF;
constexpr std::uint32_t kNormalFixedPrefix = 0x18DA0000;
constexpr std::uint32_t kNormalFixedMask = 0x1FFF0000;
constexpr std::uint32_t kFunctionalObdMask = 0x03FFFF00;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr std::uint8_t kByteBits = 8;
constexpr std::uint32_t kMaximumSeparationUs = 127000;
std::optional<isotp::Address> paired_address(const FlowAddress& transmit,
                                             const FlowPairList& pairs) {
    const auto kMatch = pairs.find_receive(transmit);
    if (!kMatch.receive || kMatch.ambiguous) {
        return std::nullopt;
    }
    return isotp::Address{.id = kMatch.receive->id,
                          .extended = kMatch.receive->extended,
                          .extension = kMatch.receive->extension};
}
std::optional<isotp::Address> receive_address(const FlowAddress& transmit,
                                              const FlowPairList& pairs) {
    if (!transmit.extended && transmit.id == kFunctional11) {
        return std::nullopt;
    }
    if (!pairs.empty()) {
        return paired_address(transmit, pairs);
    }

    if (transmit.extension) {
        return std::nullopt;
    }
    if (!transmit.extended && transmit.id <= can::kStandardIdMask - kReplyOffset) {
        return isotp::Address{.id = transmit.id + kReplyOffset, .extension = std::nullopt};
    }
    if (transmit.extended && (transmit.id & kNormalFixedMask) == kNormalFixedPrefix) {
        const auto kSwapped =
            ((transmit.id & kByteMask) << kByteBits) | ((transmit.id >> kByteBits) & kByteMask);
        return isotp::Address{
            .id = kNormalFixedPrefix | kSwapped, .extended = true, .extension = std::nullopt};
    }
    return std::nullopt;
}
struct PayloadDeleter {
    void operator()(std::uint8_t* payload) const {

        std::free(payload);
    }
};
using Payload = std::unique_ptr<std::uint8_t, PayloadDeleter>;
bool decode_payload(const RequestView& request, std::span<std::uint8_t> destination) {
    for (std::size_t index = 0; index < destination.size(); ++index) {
        const auto kByte = hex_number(
            request.hex_data.substr(index * kRequestHexDigitsPerByte, kRequestHexDigitsPerByte));
        if (!kByte) {
            return false;
        }
        destination[index] = static_cast<std::uint8_t>(*kByte);
    }
    return true;
}
std::string_view transmit_error(isotp::TransmitError error) {

    switch (error) {
    case isotp::TransmitError::kFlowTimeout:
        return "FC RX TIMEOUT";
    case isotp::TransmitError::kInvalidFlowStatus:
        return "DATA ERROR";
    case isotp::TransmitError::kInvalidRequest:
        return "?";
    case isotp::TransmitError::kNone:
    case isotp::TransmitError::kPeerOverflow:
    case isotp::TransmitError::kSendFailure:
    case isotp::TransmitError::kCancelled:
    default:
        return "CAN ERROR";
    }
}
class IsoSender final {
  public:
    IsoSender(std::span<const std::uint8_t> payload, isotp::TransmitOptions options,
              const State& state, RequestIo& io)
        : sender_(payload, options), state_(&state), io_(&io) {}
    [[nodiscard]] std::optional<Execution> run();

  private:
    [[nodiscard]] std::optional<Execution> step();
    [[nodiscard]] std::optional<Execution> next();
    [[nodiscard]] std::optional<Execution> flow();
    isotp::Transmitter sender_;
    const State* state_;
    RequestIo* io_;
    bool finished_{false};
};
std::optional<Execution> IsoSender::next() {
    if (const auto kFailed = io_->wait_until(sender_.ready_at())) {
        sender_.abort(isotp::TransmitError::kCancelled);
        return kFailed;
    }
    const auto kFrame = sender_.prepare(io_->clock().now_us());
    if (!kFrame) {
        return io_->error("?");
    }
    const bool kConfirm = !sender_.prepared_final() || state_->confirm_transmit;
    if (const auto kFailed = io_->send(*kFrame, kConfirm)) {
        sender_.abort(isotp::TransmitError::kSendFailure);
        return kFailed;
    }
    if (kConfirm) {
        const auto kConfirmedAt = io_->confirmed_transmit_time();
        if (!kConfirmedAt) {
            sender_.abort(isotp::TransmitError::kSendFailure);
            return io_->error("?");
        }
        sender_.confirmed(*kConfirmedAt, io_->confirmed_transmit_time_is_actual());
    } else {
        finished_ = true;
    }
    return std::nullopt;
}
std::optional<Execution> IsoSender::flow() {
    const auto kDeadline = sender_.flow_deadline();
    if (!kDeadline) {
        return io_->error("?");
    }
    can::Frame frame{};
    const auto kRead = io_->receive(frame, kDeadline);
    if (kRead == can::BusResult::kCancelled) {
        return io_->stopped();
    }
    if (kRead == can::BusResult::kTimeout) {
        sender_.expire(io_->clock().now_us());
        return std::nullopt;
    }
    if (kRead != can::BusResult::kOk) {
        return io_->error(kRead == can::BusResult::kOverflow ? "BUFFER FULL" : "CAN ERROR");
    }

    const auto kArrival = frame.received_us == 0 ? io_->clock().now_us() : frame.received_us;

    if (passes_segmented_flow_filters(*state_, frame)) {
        sender_.accept_flow(frame, kArrival);
    }
    sender_.expire(kArrival);
    return std::nullopt;
}
std::optional<Execution> IsoSender::step() {
    switch (sender_.state()) {
    case isotp::TransmitState::kReady:
        return next();
    case isotp::TransmitState::kWaitingFlow:
        return flow();
    case isotp::TransmitState::kComplete:
        finished_ = true;
        return std::nullopt;
    case isotp::TransmitState::kAborted:
        return io_->error(transmit_error(sender_.error()));
    case isotp::TransmitState::kPending:
    default:
        return io_->error("?");
    }
}
std::optional<Execution> IsoSender::run() {
    while (!finished_) {
        if (const auto kFailed = step()) {
            return kFailed;
        }
    }
    return std::nullopt;
}
}
std::optional<isotp::TransmitOptions> segmented_iso_options(const RequestView& request,
                                                            const State& state) {

    if (!state.protocol || !state.flow_filters_ready) {
        return std::nullopt;
    }
    return segmented_iso_options(request, state, state.protocol->preset, state.addressing);
}
std::optional<isotp::TransmitOptions> segmented_iso_options(const RequestView& request,
                                                            const State& state,
                                                            const ProtocolPreset& format,
                                                            const CanAddressing& addressing) {
    if (format.transport != CanTransport::kIsoTp || state.flow_control_timeout_us == 0) {
        return std::nullopt;
    }

    const bool kFunctionalObd =
        addressing.format == AddressFormat::kNormal &&
        (request.id & kFunctionalObdMask) == (kDefaultExtendedHeader & kFunctionalObdMask);

    constexpr std::uint32_t kFormatMask = 0x00FF0000;
    constexpr std::uint32_t kMixedFunctional = 0x00CD0000;
    const bool kFunctionalMixed = addressing.format == AddressFormat::kMixed &&
                                  (request.id & kFormatMask) == kMixedFunctional;
    if (request.extended &&
        (request.id == kDefaultExtendedHeader || kFunctionalObd || kFunctionalMixed)) {
        return std::nullopt;
    }
    const auto kExtension = transmit_extension(addressing);
    const auto kReceive =
        receive_address({.id = request.id, .extended = request.extended, .extension = kExtension},
                        state.flow_pairs);
    if (!kReceive) {
        return std::nullopt;
    }
    return isotp::TransmitOptions{
        .transmit = {.id = request.id, .extended = request.extended, .extension = kExtension},
        .flow_control = *kReceive,
        .flow_timeout_us = state.flow_control_timeout_us,
        .filler = format.variable_dlc ? std::nullopt : std::optional{kDefaultCanFiller},
        .separation_adjustment_us = state.separation_time_us.value_or(0),
        .separation_limit_us = kMaximumSeparationUs};
}
std::optional<Execution> send_segmented_iso(const RequestView& request, const State& state,
                                            RequestIo& io) {
    const auto kOptions = segmented_iso_options(request, state);
    if (!kOptions || state.transmit_allocate == nullptr) {
        return io.error("?");
    }
    const Payload kPayload{
        static_cast<std::uint8_t*>(state.transmit_allocate(request_size(request)))};
    if (!kPayload) {
        return io.error("OUT OF MEMORY");
    }
    const std::span kBytes{kPayload.get(), request_size(request)};
    if (!decode_payload(request, kBytes)) {
        return io.error("?");
    }
    return IsoSender{kBytes, *kOptions, state, io}.run();
}
}
