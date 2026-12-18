#include "cmd_core/passive_assembly.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"
#include "isotp_core/reassembler.hpp"
#include "isotp_core/receive_sessions.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {
namespace {
constexpr std::uint32_t kReplyOffset = 8;
constexpr std::uint32_t kNormalFixedPrefix = 0x18DA0000;
constexpr std::uint32_t kNormalFixedMask = 0x1FFF0000;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr unsigned int kByteBits = 8;
constexpr unsigned int kNibbleBits = 4;
constexpr std::uint8_t kFlowType = 3;
constexpr std::uint8_t kFlowSize = 3;
constexpr std::uint8_t kFlowStatusMask = 0x0F;
constexpr std::uint8_t kFlowContinue = 0;
constexpr std::uint8_t kFlowWait = 1;
std::optional<isotp::Address> default_flow_peer(const can::Frame& frame) {
    if (!frame.extended) {
        if (frame.id > can::kStandardIdMask - kReplyOffset) {
            return std::nullopt;
        }
        return isotp::Address{
            .id = frame.id + kReplyOffset, .extended = false, .extension = std::nullopt};
    }
    if ((frame.id & kNormalFixedMask) == kNormalFixedPrefix) {
        const auto kSwapped =
            ((frame.id & kByteMask) << kByteBits) | ((frame.id >> kByteBits) & kByteMask);
        return isotp::Address{
            .id = kNormalFixedPrefix | kSwapped, .extended = true, .extension = std::nullopt};
    }
    return std::nullopt;
}
bool valid_flow_frame(const can::Frame& frame, std::uint8_t offset) {
    return can::valid_frame(frame) && !frame.remote && frame.dlc > offset &&
           (frame.data.at(offset) >> kNibbleBits) == kFlowType;
}

}
PassiveReceiveAssembly::PassiveReceiveAssembly(const State& state)
    : state_(&state), sessions_({.consecutive_timeout_us = state.consecutive_timeout_us,
                                 .receive = {.zero_single = isotp::ZeroSingle::kAllow}},
                                state.receive_allocate) {}
PassiveReceiveAssembly::~PassiveReceiveAssembly() {
    clear();
}
isotp::Address PassiveReceiveAssembly::address(const can::Frame& frame) const {
    return {.id = frame.id,
            .extended = frame.extended,
            .extension = !ignore_address_extension_ && uses_address_extension(state_->addressing)
                             ? std::optional{frame.data.front()}
                             : std::nullopt};
}
std::optional<isotp::Address>
PassiveReceiveAssembly::paired_peer(const can::Frame& frame,
                                    std::optional<std::uint8_t> extension) const {
    const auto kMatch = state_->flow_pairs.find_receive(
        {.id = frame.id, .extended = frame.extended, .extension = extension});
    if (!kMatch.receive || kMatch.ambiguous) {
        return std::nullopt;
    }
    return isotp::Address{.id = kMatch.receive->id,
                          .extended = kMatch.receive->extended,
                          .extension = kMatch.receive->extension};
}
std::optional<isotp::Address> PassiveReceiveAssembly::flow_peer(const can::Frame& frame) const {
    if (!can::valid_frame(frame) || frame.remote) {
        return std::nullopt;
    }
    const bool kUsesExtension =
        !ignore_address_extension_ && uses_address_extension(state_->addressing);
    if (kUsesExtension && frame.dlc == 0) {
        return std::nullopt;
    }
    const auto kExtension = kUsesExtension ? std::optional{frame.data.front()} : std::nullopt;
    if (!state_->flow_pairs.empty()) {
        return paired_peer(frame, kExtension);
    }

    if (kUsesExtension) {
        return std::nullopt;
    }
    return default_flow_peer(frame);
}
PassiveFlowEvent PassiveReceiveAssembly::apply_flow_control(std::uint8_t status,
                                                            const isotp::Address& peer,
                                                            isotp::ReceiveFlow flow) {
    switch (status) {
    case kFlowContinue:
        return sessions_.flow_confirmed(peer, flow) ? PassiveFlowEvent::kConfirmed
                                                    : PassiveFlowEvent::kIgnored;
    case kFlowWait:
        return sessions_.flow_wait(peer, flow.at_us) ? PassiveFlowEvent::kWait
                                                     : PassiveFlowEvent::kIgnored;
    default:

        sessions_.abort(peer);
        return PassiveFlowEvent::kAborted;
    }
}
PassiveFlowEvent PassiveReceiveAssembly::observe_flow(const can::Frame& frame,
                                                      std::uint64_t arrival_us) {
    const auto kOffset = static_cast<std::uint8_t>(!ignore_address_extension_ &&
                                                   uses_address_extension(state_->addressing));
    if (!valid_flow_frame(frame, kOffset)) {
        return PassiveFlowEvent::kIgnored;
    }
    const auto kPeer = flow_peer(frame);
    if (!kPeer) {
        return PassiveFlowEvent::kIgnored;
    }
    if (frame.dlc < kOffset + kFlowSize) {

        return PassiveFlowEvent::kIgnored;
    }
    const auto kStatus = static_cast<std::uint8_t>(frame.data.at(kOffset) & kFlowStatusMask);
    if (kStatus <= kFlowWait && !sessions_.can_observe_flow(*kPeer)) {

        return PassiveFlowEvent::kIgnored;
    }
    return apply_flow_control(kStatus, *kPeer,
                              {.at_us = arrival_us, .block_size = frame.data.at(kOffset + 1)});
}
PassiveReceiveResult
PassiveReceiveAssembly::reception_result(const isotp::Address& address,
                                         const isotp::SessionReception& reception) {
    switch (reception.transport.event) {
    case isotp::ReceiveEvent::kStarted:
        return {.event = PassiveReceiveEvent::kStarted,
                .replaced = reception.transport.replaced,
                .payload = {}};
    case isotp::ReceiveEvent::kProgress:
        return {.event = PassiveReceiveEvent::kProgress, .payload = {}};
    case isotp::ReceiveEvent::kComplete:
        ++completed_messages_;
        completed_address_ = address;
        return {.event = PassiveReceiveEvent::kComplete, .payload = reception.payload};
    case isotp::ReceiveEvent::kOverflow:
        sessions_.abort(address);
        return {.event = PassiveReceiveEvent::kOverflow, .payload = {}};
    case isotp::ReceiveEvent::kIgnored:
        return {};
    case isotp::ReceiveEvent::kSequenceError:
    case isotp::ReceiveEvent::kLengthError:
    case isotp::ReceiveEvent::kMalformed:
    case isotp::ReceiveEvent::kTimeout:
    default:
        sessions_.abort(address);
        return {.event = PassiveReceiveEvent::kFailed, .payload = {}};
    }
}
PassiveReceiveResult PassiveReceiveAssembly::accept(const can::Frame& frame,
                                                    std::uint64_t arrival_us) {
    release_completed();
    if (!can::valid_frame(frame) || frame.remote) {
        return {};
    }
    if (functional_obd_first_frame(*state_, frame)) {
        return {};
    }
    const auto kAddress = address(frame);
    const auto kPrepared = sessions_.prepare(frame, kAddress);
    if (kPrepared == isotp::PrepareReception::kOverflow) {

        sessions_.abort(kAddress);
        return {.event = PassiveReceiveEvent::kOverflow, .payload = {}};
    }
    if (kPrepared != isotp::PrepareReception::kReady) {
        return {};
    }
    const auto kResult = sessions_.accept(frame, kAddress, arrival_us);
    return reception_result(kAddress, kResult);
}
void PassiveReceiveAssembly::expire(std::uint64_t now_us) {
    static_cast<void>(sessions_.expire(now_us));
}
std::optional<std::uint64_t> PassiveReceiveAssembly::next_deadline() const {
    return sessions_.next_deadline();
}
void PassiveReceiveAssembly::release_completed() {
    if (!completed_address_) {
        return;
    }
    sessions_.release_completed(*completed_address_);
    completed_address_.reset();
}
void PassiveReceiveAssembly::clear() {
    completed_address_.reset();
    completed_messages_ = 0;
    sessions_.clear();
}
}
