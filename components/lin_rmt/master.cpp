#include "driver.hpp"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"

namespace obd2::lin::rmt {
Result Driver::transfer(Frame& frame) {
    const auto kBaud = baud_;
    if (!connection_.valid() || !arm_capture(kBaud)) {
        return Result::kError;
    }
    if (!transmit(frame, kBaud, true)) {
        cancel_capture();
        return Result::kError;
    }
    const auto kResult = finish_capture(frame, kBaud);
    return connection_.valid() ? kResult : Result::kError;
}
}
