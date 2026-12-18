#include "cmd_core/default_filters.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/filter.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace obd2::cmd {
namespace {
constexpr std::size_t kStandardFilterBytes = 2;
constexpr std::size_t kExtendedFilterBytes = 4;
constexpr unsigned int kByteBits = 8;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr std::uint32_t kReplyOffset = 8;
struct PrefixRule {
    std::uint32_t pattern{};
    std::uint32_t mask{};
};

MessageFilter prefix_filter(const PrefixRule& rule, std::size_t size) {
    MessageFilter filter{.size = size};
    for (std::size_t index = 0; index < size; ++index) {
        const auto kShift = (size - index - 1) * kByteBits;
        filter.pattern.at(index) = static_cast<std::uint8_t>((rule.pattern >> kShift) & kByteMask);
        filter.mask.at(index) = static_cast<std::uint8_t>((rule.mask >> kShift) & kByteMask);
    }
    return filter;
}
}
std::optional<MessageFilter> default_iso_flow_filter(const State& state) {
    if (!state.protocol || state.protocol->preset.transport != CanTransport::kIsoTp) {
        return std::nullopt;
    }
    if (state.protocol->preset.extended) {
        const auto kSource =
            state.transmit.low24 ? *state.transmit.low24 & kByteMask : state.tester_address;
        const auto kPattern = kDefaultIso29FlowPrefix | (kSource << kByteBits);
        return prefix_filter({.pattern = kPattern, .mask = kDefaultIso29FlowMask},
                             kExtendedFilterBytes);
    }

    const auto kTransmit =
        state.transmit.low24.value_or(kDefaultStandardHeader) & can::kStandardIdMask;
    if (kTransmit != kDefaultStandardHeader) {
        if (kTransmit > can::kStandardIdMask - kReplyOffset) {
            return std::nullopt;
        }
        return prefix_filter({.pattern = kTransmit + kReplyOffset, .mask = can::kStandardIdMask},
                             kStandardFilterBytes);
    }
    return prefix_filter({.pattern = kDefaultIso11FlowPattern, .mask = kDefaultIso11FlowMask},
                         kStandardFilterBytes);
}
void install_default_iso_flow_filter(State& state) {
    state.flow_filters.clear();
    state.automatic_flow_filter = default_iso_flow_filter(state);
    state.flow_filters_ready =
        state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp;
}
void refresh_default_iso_flow_filter(State& state) {

    if (!state.automatic_filtering && !state.automatic_flow_filter) {
        return;
    }
    state.automatic_flow_filter = default_iso_flow_filter(state);
    state.flow_filters_ready =
        state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp;
}
}
