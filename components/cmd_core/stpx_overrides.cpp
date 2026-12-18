#include "stpx_overrides.hpp"

#include "cmd_core/addressing.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/stpx.hpp"
#include "cmd_core/transmit.hpp"

#include <cstdint>

namespace obd2::cmd {
StpxOverrides::StpxOverrides(State& state, const StpxParameters& parameters)
    : state_(&state), protocol_(state.protocol), transmit_(state.transmit),
      addressing_(state.addressing), receive_address_(state.receive_address_override),
      flow_filter_(state.automatic_flow_filter), timeout_us_(state.response_timeout_us),
      timer_source_(state.response_timer_source), response_wait_(state.response_wait),
      transmit_segmentation_(state.transmit_segmentation), flow_ready_(state.flow_filters_ready) {
    state.transmit_segmentation = true;
    if (parameters.header && state.protocol) {
        state.transmit.low24 = parameters.header->id & kHeaderDataMask;
        state.transmit.priority =
            static_cast<std::uint8_t>(parameters.header->id >> kPriorityShift);
        state.protocol->preset.extended = parameters.header->extended;
    }
    if (parameters.timeout_ms) {
        constexpr std::uint64_t kMicrosPerMillisecond = 1000;
        state.response_timeout_us = std::uint64_t{*parameters.timeout_ms} * kMicrosPerMillisecond;
        state.response_timer_source = ResponseTimerSource::kMilliseconds;
    }
    if (parameters.responses) {
        state.response_wait = *parameters.responses != 0;
    }
    if (parameters.extension && state.protocol &&
        state.protocol->preset.transport == CanTransport::kIsoTp) {
        state.addressing = {.format = AddressFormat::kExtended,
                            .target = *parameters.extension,
                            .origin = AddressingOrigin::kAtCea};
        state.receive_address_override.reset();
    }
    refresh_default_iso_flow_filter(state);
}
StpxOverrides::~StpxOverrides() {
    state_->protocol = protocol_;
    state_->transmit = transmit_;
    state_->addressing = addressing_;
    state_->receive_address_override = receive_address_;
    state_->automatic_flow_filter = flow_filter_;
    state_->response_timeout_us = timeout_us_;
    state_->response_timer_source = timer_source_;
    state_->response_wait = response_wait_;
    state_->transmit_segmentation = transmit_segmentation_;
    state_->flow_filters_ready = flow_ready_;
}
}
