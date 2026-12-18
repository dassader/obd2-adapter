#include "reset_commands.hpp"

#include "can_core/bus.hpp"
#include "can_core/cancellation.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/runtime_defaults.hpp"
#include "cmd_core/state.hpp"
#include "config_core/identity_store.hpp"
#include "protocol_memory.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
enum class ResetKind : std::uint8_t { kCold, kWarm };
constexpr std::uint64_t kColdResetDelayUs = 800000;
constexpr std::uint64_t kWarmResetDelayUs = 2000;

class DisconnectControl final : public can::Cancellation {
  public:
    explicit DisconnectControl(OperationControl* control) : control_(control) {}
    bool stop_requested() override {
        if (control_ == nullptr) {
            return false;
        }
        if (control_->connected()) {
            control_->discard_reset_input();
        }
        return !control_->connected();
    }

  private:
    OperationControl* control_;
};

std::optional<ResetKind> reset_kind(std::string_view command) {
    if (command == "ATZ") {
        return ResetKind::kCold;
    }
    if (command == "ATWS") {
        return ResetKind::kWarm;
    }
    return std::nullopt;
}

bool teardown_bus(can::Bus* bus) {
    if (bus == nullptr) {
        return true;
    }

    return bus->close() == can::BusResult::kOk;
}

bool wait_for_startup(const AdapterResetContext& context, std::uint64_t delay_us) {
    if (context.clock == nullptr || context.waiter == nullptr) {

        return false;
    }
    constexpr auto kMaximum = std::numeric_limits<std::uint64_t>::max();
    const auto kNow = context.clock->now_us();
    const auto kDeadline = kNow > kMaximum - delay_us ? kMaximum : kNow + delay_us;

    DisconnectControl connection{context.control};
    return context.waiter->wait_until(kDeadline, &connection) && !connection.stop_requested();
}

void apply_reset_state(State& state, const RuntimeDefaults& defaults,
                       const AdapterResetContext& context, bool teardown_ok) {
    restore_runtime_defaults(state, defaults);
    if (teardown_ok && context.bus != nullptr) {
        (void)restore_saved_protocol(state, context.protocol_store, context.bus->clock_hz());
    }
    if (context.reset_periodic_messages != nullptr) {
        context.reset_periodic_messages(context.periodic_owner);
    }
    if (!teardown_ok) {

        state.protocol.reset();
        state.protocol_selection = ProtocolSelection::kFixed;
        state.automatic_start.reset();
        state.unsupported_protocol.reset();
    }
}

Execution reset_failure() {
    return Execution{.kind = ReplyKind::kError,
                     .delivered = false,
                     .prompt_written = false,
                     .reset_applied = true};
}

Execution deliver_startup(const AdapterResetContext& context, ResetKind kind, Replies& replies) {
    const auto kDelay = kind == ResetKind::kCold ? kColdResetDelayUs : kWarmResetDelayUs;
    if (!wait_for_startup(context, kDelay) || context.identity_store == nullptr) {
        return reset_failure();
    }
    const auto kRead = context.identity_store->read_identity(config::IdentitySlot::kAti);
    const auto kIdentity = config::identity_response(kRead, config::IdentitySlot::kAti);
    if (!kIdentity) {

        return reset_failure();
    }

    bool delivered =
        replies.begin_data() && replies.line("") && replies.line("") && replies.line(*kIdentity);
    if (delivered) {
        delivered = replies.finish();
    }
    return Execution{.kind = ReplyKind::kOk,
                     .delivered = delivered,
                     .prompt_written = true,
                     .reset_applied = true};
}
}

std::optional<Execution> apply_reset_command(std::string_view command, State& state,
                                             AdapterResetContext context, Replies& replies) {
    const auto kKind = reset_kind(command);
    if (!kKind) {
        return std::nullopt;
    }
    const bool kTeardownOk = teardown_bus(context.bus);
    apply_reset_state(state, context.defaults.get(), context, kTeardownOk);
    if (!kTeardownOk) {

        return reset_failure();
    }
    return deliver_startup(context, *kKind, replies);
}
}
