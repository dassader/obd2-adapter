#include "segmented_j1939.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/filter.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transmitter.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "request_io.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
namespace obd2::cmd {
std::optional<j1939::TransmitOptions> segmented_j1939_options(const RequestView& request) {

    const auto kId = j1939::decode_can_id(request.id, request.extended);
    const auto kSize = request_size(request);
    if (!kId || kSize < j1939::kMinimumTransportPayload ||
        kSize > j1939::kMaximumTransportPayload) {
        return std::nullopt;
    }
    return j1939::TransmitOptions{.source = kId->source,
                                  .destination = kId->destination,
                                  .priority = kId->priority,
                                  .pgn = kId->pgn};
}
bool j1939_control_matches(const j1939::TransmitOptions& kOptions,
                           const j1939::ControlFrame& kControl) {
    return kOptions.destination != j1939::kBroadcastAddress &&
           kControl.source == kOptions.destination && kControl.destination == kOptions.source &&
           kControl.pgn == kOptions.pgn &&
           (kControl.control == j1939::Control::kCts ||
            kControl.control == j1939::Control::kEndOfMessageAck ||
            kControl.control == j1939::Control::kAbort);
}
bool j1939_transmit_accepts(const State& state, const can::Frame& kFrame) {
    return receive_id_width_allows(state, kFrame) && accepts_hardware_filter(state, kFrame) &&
           matches_transmitter(state, kFrame) && !state.block_filters.matches(kFrame);
}
namespace {
struct FreePayload {
    void operator()(std::uint8_t* kBytes) const {

        std::free(kBytes);
    }
};
using Payload = std::unique_ptr<std::uint8_t, FreePayload>;
class Sender final {
  public:
    Sender(std::span<const std::uint8_t> kPayload, j1939::TransmitOptions kOptions,
           const State& state, RequestIo& io)
        : sender_(kPayload, kOptions), options_(kOptions), state_(&state), io_(&io) {}
    std::optional<Execution> run();

  private:
    std::optional<Execution> step();
    std::optional<Execution> next();
    std::optional<Execution> receive();
    std::optional<Execution> failed();
    void refresh_final_confirmation();
    void stop_connection();
    j1939::Transmitter sender_;
    j1939::TransmitOptions options_;
    const State* state_;
    RequestIo* io_;
    bool finished_{};
    bool unconfirmed_final_{};
};
std::optional<Execution> Sender::next() {
    if (const auto kStopped = io_->wait_until(sender_.ready_at())) {
        stop_connection();
        return kStopped;
    }
    const auto kFrame = sender_.prepare(io_->clock().now_us());
    if (!kFrame) {
        return std::nullopt;
    }
    const bool kConfirm = state_->confirm_transmit || !sender_.prepared_final();
    if (const auto kFailure = io_->send(*kFrame, kConfirm, options_.timing.tr_timeout_ms)) {
        sender_.abort(j1939::TransmitError::kCancelled);
        return kFailure;
    }
    if (!kConfirm) {
        finished_ = options_.destination == j1939::kBroadcastAddress;
        unconfirmed_final_ = !finished_;

        sender_.confirmed(io_->clock().now_us(), false);
        return std::nullopt;
    }
    sender_.confirmed(io_->confirmed_transmit_time().value_or(io_->clock().now_us()),
                      io_->confirmed_transmit_time_is_actual());
    return std::nullopt;
}
void Sender::stop_connection() {
    sender_.cancel();
    const auto kAbort = sender_.take_abort_frame();
    const auto kStatus = io_->bus().status();
    const auto kTimeout = effective_transmit_timeout_ms(*state_);
    if (!kAbort || !kStatus || !kTimeout || !io_->bus().is_open() || kStatus->bus_off ||
        kStatus->transmit_pending || io_->control() == nullptr ||
        io_->control()->reason() != StopReason::kCharacter) {
        return;
    }

    static_cast<void>(io_->bus().send_with_options(
        *kAbort,
        {.access_timeout_ms = *kTimeout, .overall_timeout_ms = options_.timing.tr_timeout_ms}));
}
void Sender::refresh_final_confirmation() {
    if (unconfirmed_final_) {
        if (const auto kCompleted = io_->confirmed_transmit_time()) {
            sender_.final_confirmation(*kCompleted, io_->confirmed_transmit_time_is_actual());
            unconfirmed_final_ = false;
        }
    }
}
std::optional<Execution> Sender::receive() {
    refresh_final_confirmation();
    can::Frame frame;
    const auto kResult = io_->receive(frame, sender_.next_deadline_us());
    refresh_final_confirmation();
    if (kResult == can::BusResult::kCancelled) {
        stop_connection();
        return io_->stopped();
    }
    if (kResult == can::BusResult::kTimeout) {
        sender_.expire(io_->clock().now_us());
        return std::nullopt;
    }
    if (kResult != can::BusResult::kOk) {
        return io_->error(kResult == can::BusResult::kOverflow ? "BUFFER FULL" : "CAN ERROR");
    }
    const auto kArrival = frame.received_us == 0 ? io_->clock().now_us() : frame.received_us;
    const auto kControl = j1939::decode_control(frame);
    if (kControl && j1939_transmit_accepts(*state_, frame)) {
        sender_.accept_control(*kControl, kArrival);
        if (j1939_control_matches(options_, *kControl)) {
            unconfirmed_final_ = false;
        }
    }
    sender_.expire(kArrival);
    return std::nullopt;
}
std::optional<Execution> Sender::failed() {
    if (const auto kAbort = sender_.take_abort_frame()) {
        if (const auto kFailure = io_->send(*kAbort, true, options_.timing.tr_timeout_ms)) {
            return kFailure;
        }
    }
    return io_->error(sender_.error() == j1939::TransmitError::kTimeout ? "BUS BUSY" : "CAN ERROR");
}
std::optional<Execution> Sender::step() {
    switch (sender_.state()) {
    case j1939::TransmitState::kReady:
        return next();
    case j1939::TransmitState::kWaitingCts:
    case j1939::TransmitState::kWaitingEoma:
        return receive();
    case j1939::TransmitState::kComplete:
        return std::nullopt;
    case j1939::TransmitState::kAborted:
        return failed();
    case j1939::TransmitState::kPending:
    default:
        return io_->error("CAN ERROR");
    }
}
std::optional<Execution> Sender::run() {
    while (!finished_) {
        if (sender_.state() == j1939::TransmitState::kComplete) {
            return std::nullopt;
        }
        if (const auto kFailed = step()) {
            return kFailed;
        }
    }
    return std::nullopt;
}
}
std::optional<Execution> send_segmented_j1939(const RequestView& request, const State& state,
                                              RequestIo& io) {
    const auto kOptions = segmented_j1939_options(request);
    if (!kOptions || state.transmit_allocate == nullptr) {
        return io.error("?");
    }
    const Payload kPayload{
        static_cast<std::uint8_t*>(state.transmit_allocate(request_size(request)))};
    if (!kPayload) {
        return io.error("OUT OF MEMORY");
    }
    const std::span kBytes{kPayload.get(), request_size(request)};
    for (std::size_t index = 0; index < kBytes.size(); ++index) {
        const auto kValue = hex_number(
            request.hex_data.substr(index * kRequestHexDigitsPerByte, kRequestHexDigitsPerByte));
        if (!kValue) {
            return io.error("?");
        }
        kBytes[index] = static_cast<std::uint8_t>(*kValue);
    }
    return Sender{kBytes, *kOptions, state, io}.run();
}
}
