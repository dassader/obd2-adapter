#include "can_responses.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/pci.hpp"
#include "isotp_core/receive_sessions.hpp"
#include "request_io.hpp"
#include "response_result.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
namespace obd2::cmd {
ResponseResult CanResponses::raw(const can::Frame& frame) {
    const auto kText = frame_text(frame, state_->presentation);
    if (!kText) {
        return {.finished = io_->error("CAN ERROR")};
    }
    return io_->line(kText->view()) ? ResponseResult{.accepted = true, .finished = std::nullopt}
                                    : ResponseResult{.finished = io_->output_failure()};
}

ResponseResult CanResponses::raw_classified(const can::Frame& frame) {
    if (!visible_raw_frame(*state_, frame)) {
        return {};
    }
    auto result = raw(frame);
    if (result.accepted && !frame.remote) {
        io_->note_valid_response();
    }
    return result;
}

ResponseResult CanResponses::iso(const can::Frame& frame, const std::optional<isotp::Pci>& pci) {
    if (!state_->can_auto_format || frame.remote) {
        auto result = raw(frame);
        result.countable = !state_->receive_segmentation || !pci || pci->kind != isotp::Kind::kFlow;
        return result;
    }
    if (!pci) {
        return {};
    }
    const auto kAddress = uses_address_extension(state_->addressing)
                              ? std::optional{frame.data.front()}
                              : std::nullopt;
    const auto kLines = formatted_.format(frame, *pci, state_->presentation, kAddress);
    if (!kLines) {
        return {.finished = io_->error("BUFFER FULL")};
    }
    for (std::size_t index = 0; index < kLines->count; ++index) {
        if (!io_->line(kLines->lines.at(index).view())) {
            return {.finished = io_->output_failure()};
        }
    }

    return {.accepted = true,
            .countable = !state_->receive_segmentation || pci->kind != isotp::Kind::kFlow,
            .finished = std::nullopt};
}

bool CanResponses::blocked(const can::Frame& frame) const {
    return state_->block_filters.matches(frame) ||
           (frame.remote && state_->can_auto_format && !state_->presentation.headers);
}

bool CanResponses::assembly_presentation(const can::Frame& frame) const {

    return state_->receive_segmentation && !frame.remote;
}

std::optional<can::Frame> CanResponses::overflow_frame(const can::Frame& frame) const {
    if (!state_->protocol || !state_->flow_control.enabled) {
        return std::nullopt;
    }
    auto reply = routed_flow_reply(state_->flow_control, frame, state_->flow_pairs,
                                   {.variable_dlc = state_->protocol->preset.variable_dlc,
                                    .address = transmit_extension(state_->addressing)});
    const auto kPci = reply.frame
                          ? isotp::decode(*reply.frame, uses_address_extension(state_->addressing))
                          : std::nullopt;
    if (!reply.supported || !reply.frame || !kPci || kPci->kind != isotp::Kind::kFlow) {
        return std::nullopt;
    }
    constexpr std::uint8_t kOverflowPci = 0x32;
    const auto kOffset = static_cast<std::size_t>(uses_address_extension(state_->addressing));
    reply.frame->data.at(kOffset) = kOverflowPci;
    return reply.frame;
}
ResponseResult CanResponses::receive_overflow(const can::Frame& frame) {

    cancel_replaced_assembly_flows(address(frame));
    if (const auto kReply = overflow_frame(frame)) {
        if (const auto kFailed = io_->send(*kReply, state_->confirm_transmit)) {
            return {.finished = kFailed};
        }
    }

    return {.finished = io_->error("BUFFER FULL")};
}

std::optional<ResponseResult> CanResponses::prepared(const can::Frame& frame,
                                                     const std::optional<isotp::Pci>& pci) {
    if (!pci || pci->kind == isotp::Kind::kFlow) {
        return std::nullopt;
    }
    switch (assembled_.prepare(frame)) {
    case isotp::PrepareReception::kReady:
        return std::nullopt;
    case isotp::PrepareReception::kOverflow:
        return receive_overflow(frame);
    case isotp::PrepareReception::kMalformed:
    case isotp::PrepareReception::kIgnored:
    default:

        return ResponseResult{};
    }
}

std::optional<ResponseResult>
CanResponses::prepare_classified(const can::Frame& frame, const std::optional<isotp::Pci>& pci) {
    if (const auto kPrepared = prepared(frame, pci)) {
        return kPrepared;
    }
    if (pci && (pci->kind == isotp::Kind::kSingle || pci->kind == isotp::Kind::kFirst)) {

        cancel_replaced_assembly_flows(address(frame));
    }
    return std::nullopt;
}
ResponseResult CanResponses::classified(const can::Frame& frame,
                                        const std::optional<isotp::Pci>& pci,
                                        std::uint64_t arrival_us) {
    const bool kBlocked = blocked(frame);
    const bool kAssemble = assembly_presentation(frame);
    if (kAssemble && !kBlocked) {
        if (const auto kPrepared = prepare_classified(frame, pci)) {
            return *kPrepared;
        }
    }
    const auto kFlow = pci ? flow(frame, *pci, false, kAssemble && !kBlocked) : ResponseFlow{};
    if (kFlow.finished) {
        return {.finished = kFlow.finished};
    }

    if (kBlocked) {
        assembled_.discard_prepared();
        return {};
    }
    if (kAssemble && pci && pci->kind != isotp::Kind::kFlow) {
        return assembled(frame, *pci, arrival_us, kFlow);
    }
    return iso(frame, pci);
}

ResponseResult CanResponses::accept(const can::Frame& frame, std::uint64_t arrival_us) {
    if (!can::valid_frame(frame)) {
        return {.finished = io_->error("CAN ERROR")};
    }
    if (const auto kIsoFailed = poll_iso_confirmation()) {
        return {.finished = kIsoFailed};
    }
    if (!receive_id_width_allows(*state_, frame)) {
        return {};
    }

    if (!accepts_hardware_filter(*state_, frame)) {
        return {};
    }

    if (!accepts_addressed_frame(*state_, frame)) {
        return {};
    }
    if (!matches_transmitter(*state_, frame)) {
        return {};
    }
    if (j1939_protocol_selected(*state_)) {
        return j1939_response_dispatch(frame, arrival_us);
    }
    if (!is_isotp_frame(*state_, frame)) {
        return raw_classified(frame);
    }
    return accept_iso(frame, arrival_us);
}
ResponseResult CanResponses::accept_iso(const can::Frame& frame, std::uint64_t arrival_us) {
    const bool kDecodeMessage = state_->can_auto_format || state_->receive_segmentation;
    if (kDecodeMessage && functional_obd_first_frame(*state_, frame)) {
        return {};
    }
    const auto kPci =
        isotp::decode(frame, uses_address_extension(state_->addressing), isotp::ZeroSingle::kAllow);
    if (!frame.remote && !kPci && kDecodeMessage) {
        return {};
    }
    auto result = classified(frame, kPci, arrival_us);
    if (result.accepted && !frame.remote && kPci && kPci->kind != isotp::Kind::kFlow) {
        io_->note_valid_response();
    }
    return result;
}
}
