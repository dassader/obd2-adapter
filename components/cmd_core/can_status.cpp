#include "can_status.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/replies.hpp"

#include <cstdint>
#include <limits>
#include <optional>
namespace obd2::cmd {
Execution read_can_status(can::Bus* bus, Replies& replies) {
    if (bus == nullptr) {
        return {.kind = ReplyKind::kError, .delivered = replies.write(ReplyKind::kError, "?")};
    }

    auto status = bus->status();
    if (!status && !bus->is_open()) {
        status = can::BusStatus{};
    }
    constexpr auto kMaximumCounter = std::numeric_limits<std::uint8_t>::max();
    if (!status || status->rx_errors > kMaximumCounter) {
        return {.kind = ReplyKind::kError,
                .delivered = replies.write(ReplyKind::kError, "CAN ERROR")};
    }
    FrameText text;
    text.append("T:");
    if (status->bus_off || status->tx_errors > kMaximumCounter) {
        text.append("OFF");
    } else {
        text.hex(status->tx_errors, HexWidth::kByte);
    }
    text.append(" R:");
    text.hex(status->rx_errors, HexWidth::kByte);

    return {.kind = ReplyKind::kData, .delivered = replies.write(ReplyKind::kData, text.view())};
}
}
