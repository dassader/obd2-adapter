#ifndef OBD2_CMD_CORE_FLOW_CONTROL_HPP
#define OBD2_CMD_CORE_FLOW_CONTROL_HPP
#include "can_core/bus.hpp"
#include "cmd_core/flow_pairs.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
namespace obd2::cmd {
inline constexpr std::size_t kMaximumFlowDataBytes = 5;
inline constexpr std::uint8_t kDefaultCanFiller = 0;
enum class FlowMode : std::uint8_t { kAutomatic, kCustom, kCustomData, kReceivedIdCustomData };
struct FlowHeader {
    std::uint32_t id{};
    bool extended{false};
};
struct FlowData {
    std::array<std::uint8_t, kMaximumFlowDataBytes> bytes{};
    std::uint8_t size{};
};
struct FlowControl {
    bool enabled{true};
    bool every_frame{false};
    FlowMode mode{FlowMode::kAutomatic};
    std::optional<FlowHeader> header;
    std::optional<FlowData> data;
};
struct FlowOptions {
    bool variable_dlc{false};
    std::optional<std::uint8_t> address;
};
struct FlowReply {
    std::optional<can::Frame> frame;
    bool supported{true};
};

[[nodiscard]] FlowReply routed_flow_reply(const FlowControl& control, const can::Frame& received,
                                          const FlowPairList& pairs, FlowOptions options);

[[nodiscard]] bool flow_reply_supported(const FlowControl& control);
[[nodiscard]] std::optional<can::Frame>
flow_reply(const FlowControl& control, const can::Frame& received, bool variable_dlc,
           std::optional<std::uint8_t> address = std::nullopt);
[[nodiscard]] std::optional<can::Frame> custom_flow_reply(const FlowControl& control,
                                                          bool variable_dlc);
}
#endif
