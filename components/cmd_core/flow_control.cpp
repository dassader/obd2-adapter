#include "cmd_core/flow_control.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/flow_pairs.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
namespace obd2::cmd {
namespace {
constexpr std::uint32_t kReplyOffset = 8;
constexpr std::uint32_t kNormalFixedPrefix = 0x18DA0000;
constexpr std::uint32_t kNormalFixedMask = 0x1FFF0000;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr unsigned int kByteBits = 8;

constexpr FlowData kStandardFlow{.bytes = {0x30, 0, 0}, .size = 3};
FlowData standard_data(std::optional<std::uint8_t> address) {
    auto data = kStandardFlow;
    if (address) {
        for (auto index = std::size_t{data.size}; index != 0; --index) {
            data.bytes.at(index) = data.bytes.at(index - 1);
        }
        data.bytes.front() = *address;
        ++data.size;
    }
    return data;
}
std::optional<FlowHeader> automatic_header(const can::Frame& frame) {
    if (!can::valid_frame(frame)) {
        return std::nullopt;
    }
    if (!frame.extended) {
        return frame.id >= kReplyOffset ? std::optional{FlowHeader{.id = frame.id - kReplyOffset}}
                                        : std::nullopt;
    }
    if ((frame.id & kNormalFixedMask) != kNormalFixedPrefix) {
        return std::nullopt;
    }
    const auto kSwapped =
        ((frame.id & kByteMask) << kByteBits) | ((frame.id >> kByteBits) & kByteMask);
    return FlowHeader{.id = kNormalFixedPrefix | kSwapped, .extended = true};
}
}
FlowReply routed_flow_reply(const FlowControl& control, const can::Frame& received,
                            const FlowPairList& pairs, FlowOptions options) {
    if (!control.enabled) {
        return {.frame = std::nullopt};
    }

    if (pairs.empty() || control.mode == FlowMode::kCustom ||
        control.mode == FlowMode::kReceivedIdCustomData) {
        const auto kFrame = flow_reply(control, received, options.variable_dlc, options.address);
        return {.frame = kFrame, .supported = kFrame.has_value()};
    }
    const auto kMatch =
        pairs.find(received, options.address, control.mode == FlowMode::kCustomData);
    if (kMatch.ambiguous) {
        return {.frame = std::nullopt, .supported = false};
    }
    if (!kMatch.transmit) {
        return {.frame = std::nullopt};
    }
    auto generated = control;
    generated.mode = FlowMode::kCustom;
    generated.header = FlowHeader{.id = kMatch.transmit->id, .extended = kMatch.transmit->extended};
    if (control.mode == FlowMode::kAutomatic) {
        const auto kAddress =
            kMatch.transmit->extension ? kMatch.transmit->extension : options.address;
        generated.data = standard_data(kAddress);
    }
    const auto kFrame = custom_flow_reply(generated, options.variable_dlc);
    return {.frame = kFrame, .supported = kFrame.has_value()};
}
bool flow_reply_supported(const FlowControl& control) {
    if (!control.enabled || control.mode == FlowMode::kAutomatic) {
        return true;
    }
    if (!control.data || control.data->size == 0 || control.data->size > kMaximumFlowDataBytes) {
        return false;
    }
    return control.mode == FlowMode::kCustomData ||
           control.mode == FlowMode::kReceivedIdCustomData ||
           (control.mode == FlowMode::kCustom && control.header.has_value());
}
std::optional<can::Frame> flow_reply(const FlowControl& control, const can::Frame& received,
                                     bool variable_dlc, std::optional<std::uint8_t> address) {
    if (!control.enabled) {
        return std::nullopt;
    }
    if (control.mode == FlowMode::kCustom) {
        return custom_flow_reply(control, variable_dlc);
    }
    const auto kHeader =
        control.mode == FlowMode::kReceivedIdCustomData && can::valid_frame(received)
            ? std::optional{FlowHeader{.id = received.id, .extended = received.extended}}
            : automatic_header(received);
    if (!kHeader ||
        (control.mode != FlowMode::kAutomatic && control.mode != FlowMode::kCustomData &&
         control.mode != FlowMode::kReceivedIdCustomData)) {
        return std::nullopt;
    }
    auto generated = control;
    generated.mode = FlowMode::kCustom;
    generated.header = kHeader;
    if (control.mode == FlowMode::kAutomatic) {
        generated.data = standard_data(address);
    }
    return custom_flow_reply(generated, variable_dlc);
}
std::optional<can::Frame> custom_flow_reply(const FlowControl& control, bool variable_dlc) {
    if (!control.enabled || control.mode != FlowMode::kCustom || !control.header || !control.data ||
        control.data->size == 0 || control.data->size > kMaximumFlowDataBytes) {
        return std::nullopt;
    }
    can::Frame frame{.id = control.header->id,
                     .dlc = variable_dlc ? control.data->size
                                         : static_cast<std::uint8_t>(can::kMaximumDataLength),
                     .extended = control.header->extended};
    frame.data.fill(kDefaultCanFiller);
    for (std::size_t index = 0; index < control.data->size; ++index) {
        frame.data.at(index) = control.data->bytes.at(index);
    }
    return can::valid_frame(frame) ? std::optional{frame} : std::nullopt;
}
}
