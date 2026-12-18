#ifndef OBD2_TP20_ENGINE_INTERNAL_HPP
#define OBD2_TP20_ENGINE_INTERNAL_HPP
#include "can_core/bus.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
namespace obd2::tp20::detail {
inline std::size_t timer_index(Timer timer) {
    return static_cast<std::size_t>(timer);
}
inline bool pending_control(const Channel& channel) {
    return channel.control_count != 0 && channel.state != ChannelState::kClosing &&
           channel.state != ChannelState::kRetired;
}
inline bool invalid_length(const Channel& channel, std::size_t count, bool end, bool ack) {
    return std::cmp_greater(count, channel.assembly.length - channel.received) ||
           end != (channel.received + count == channel.assembly.length) ||
           (!ack && channel.rx_block + 1 >= channel.local.block_size());
}
inline can::Frame byte_frame(std::uint16_t identifier, std::uint8_t byte) {
    return {.id = identifier, .data = {byte}, .dlc = 1};
}
inline bool same_frame(const can::Frame& left, const can::Frame& right) {
    return left.id == right.id && left.dlc == right.dlc && left.extended == right.extended &&
           left.remote == right.remote &&
           std::ranges::equal(std::span{left.data}.first(left.dlc),
                              std::span{right.data}.first(right.dlc));
}
inline bool history_contains(const Channel& channel, const can::Frame& frame) {
    return std::ranges::any_of(
        std::span{channel.history}.first(channel.history_count),
        [&frame](const can::Frame& previous) { return same_frame(previous, frame); });
}

}
#endif
