#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/iso_text.hpp"
#include "cmd_core/j1939_receive.hpp"
#include "cmd_core/passive_assembly.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/pci.hpp"
#include "monitor_internal.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::cmd::monitor {
namespace {}
bool CanMonitor::annotates(const can::Frame& frame, bool iso, bool assemble) const {
    return iso && (state_->can_auto_format || assemble) && !frame.remote;
}
std::optional<MonitorEnd> CanMonitor::emit(const can::Frame& frame, bool& count_message,
                                           std::uint64_t arrival_us) {
    const bool kIso = iso_classified(frame);
    const bool kAssemble = assembling(frame);

    const bool kAnnotated = annotates(frame, kIso, kAssemble);
    const bool kRaw = !kIso || !state_->can_auto_format || frame.remote;
    count_message = !kAssemble;
    if (kAnnotated && functional_obd_first_frame(*state_, frame)) {
        count_message = false;
        return std::nullopt;
    }
    std::optional<isotp::Pci> pci;
    if (kAnnotated) {
        pci = isotp::decode(frame, uses_iso_extension(), isotp::ZeroSingle::kAllow);
    }
    if (kAssemble && pci && pci->kind != isotp::Kind::kFlow) {
        return emit_assembled(frame, count_message, arrival_us);
    }
    if (kRaw || !pci) {
        return emit_raw(frame, kAnnotated && !pci);
    }
    return emit_formatted_iso(frame, *pci);
}
std::optional<MonitorEnd> CanMonitor::emit_assembled(const can::Frame& frame, bool& count_message,
                                                     std::uint64_t arrival_us) {
    const auto kResult = assembly_.accept(frame, arrival_us);
    switch (kResult.event) {
    case PassiveReceiveEvent::kStarted:
    case PassiveReceiveEvent::kProgress:
        return std::nullopt;
    case PassiveReceiveEvent::kComplete: {
        const auto kEnd = emit_payload(frame, kResult.payload);

        assembly_.release_completed();
        count_message = !kEnd;
        return kEnd;
    }
    case PassiveReceiveEvent::kOverflow:
        return MonitorEnd::kOverflow;
    case PassiveReceiveEvent::kFailed:
    case PassiveReceiveEvent::kIgnored:
    default:

        return std::nullopt;
    }
}
std::optional<MonitorEnd> CanMonitor::emit_payload(const can::Frame& frame,
                                                   std::span<const std::uint8_t> payload) {
    const auto kAddress = uses_iso_extension() ? std::optional{frame.data.front()} : std::nullopt;
    const auto kPrefix = assembled_prefix(frame, state_->presentation, payload.size(), kAddress);
    if (!kPrefix) {
        return MonitorEnd::kOutputFailure;
    }
    return emit_message(payload, kPrefix->view());
}
std::optional<MonitorEnd> CanMonitor::emit_message(std::span<const std::uint8_t> payload,
                                                   std::string_view prefix) {
    if (!started_ && !replies_->begin_data()) {
        return MonitorEnd::kOutputFailure;
    }
    started_ = true;
    switch (replies_->hex_line(
        payload,
        {.spaces = state_->presentation.spaces, .cancellation = control_, .prefix = prefix})) {
    case HexLineResult::kWritten:
        return std::nullopt;
    case HexLineResult::kCancelled:
        return cancellation();
    case HexLineResult::kFailed:
    default:
        return MonitorEnd::kOutputFailure;
    }
}
std::optional<MonitorEnd> CanMonitor::emit_raw(const can::Frame& frame, bool invalid_pci) {
    auto text = frame_text(frame, state_->presentation);
    if (!text) {
        return MonitorEnd::kOutputFailure;
    }
    if (invalid_pci) {

        if (!text->view().ends_with(' ')) {
            text->character(' ');
        }
        text->append("<DATA ERROR");
    }
    return emit_line(text->view()) ? std::nullopt : std::optional{MonitorEnd::kOutputFailure};
}
std::optional<MonitorEnd> CanMonitor::emit_formatted_iso(const can::Frame& frame,
                                                         const isotp::Pci& pci) {
    const auto kAddress = uses_iso_extension() ? std::optional{frame.data.front()} : std::nullopt;
    const auto kLines = formatted_.format(frame, pci, state_->presentation, kAddress);
    if (!kLines) {
        return MonitorEnd::kOverflow;
    }
    for (std::size_t index = 0; index < kLines->count; ++index) {
        if (!emit_line(kLines->lines.at(index).view())) {
            return MonitorEnd::kOutputFailure;
        }
    }
    return std::nullopt;
}
bool CanMonitor::emit_line(std::string_view text) {
    if (!started_ && !replies_->begin_data()) {
        return false;
    }
    started_ = true;
    return replies_->line(text);
}
Execution CanMonitor::finish(MonitorEnd end) {
    assembly_.clear();
    if (j1939_receiver_) {
        j1939_receiver_->clear();
    }
    reset_j1939_filter_contexts();
    const auto kClosed = bus_->close();
    if (end == MonitorEnd::kDisconnected || end == MonitorEnd::kOutputFailure) {
        return {.kind = ReplyKind::kError, .delivered = false};
    }
    if (kClosed != can::BusResult::kOk) {
        return error(*replies_, "CAN ERROR", started_);
    }
    switch (end) {
    case MonitorEnd::kCount:
        return {.kind = ReplyKind::kData, .delivered = true};
    case MonitorEnd::kStopped:
        return error(*replies_, "STOPPED", started_);
    case MonitorEnd::kOverflow:
        return error(*replies_, "BUFFER FULL", started_);
    case MonitorEnd::kDisconnected:
    case MonitorEnd::kOutputFailure:
        return {.kind = ReplyKind::kError, .delivered = false};
    case MonitorEnd::kFailure:
    default:
        return error(*replies_, "CAN ERROR", started_);
    }
}
}
