#ifndef OBD2_CMD_CORE_STPX_OVERRIDES_HPP
#define OBD2_CMD_CORE_STPX_OVERRIDES_HPP

#include "cmd_core/state.hpp"
#include "cmd_core/stpx.hpp"

namespace obd2::cmd {
class StpxOverrides final {
  public:
    StpxOverrides(State& state, const StpxParameters& parameters);
    StpxOverrides(const StpxOverrides&) = delete;
    StpxOverrides& operator=(const StpxOverrides&) = delete;
    StpxOverrides(StpxOverrides&&) = delete;
    StpxOverrides& operator=(StpxOverrides&&) = delete;
    ~StpxOverrides();

  private:
    State* state_;
    std::optional<SelectedProtocol> protocol_;
    TransmitHeader transmit_;
    CanAddressing addressing_;
    std::optional<std::uint8_t> receive_address_;
    std::optional<MessageFilter> flow_filter_;
    std::uint64_t timeout_us_;
    ResponseTimerSource timer_source_;
    bool response_wait_;
    bool transmit_segmentation_;
    bool flow_ready_;
};
}
#endif
