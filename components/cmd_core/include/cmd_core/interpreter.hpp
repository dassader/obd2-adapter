#ifndef OBD2_CMD_CORE_INTERPRETER_HPP
#define OBD2_CMD_CORE_INTERPRETER_HPP

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "cmd_core/checked_text.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/request_timing.hpp"
#include "cmd_core/runtime_defaults.hpp"
#include "cmd_core/state.hpp"
#include "config_core/identity_store.hpp"
#include "config_core/protocol_store.hpp"
#include "config_core/store.hpp"
#include "config_core/user_byte_store.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace obd2::cmd {

class Command;
class PeriodicService;

class Interpreter {
  public:
    Interpreter() : previous_input_(state_.text_allocate) {}
    explicit Interpreter(State initial)
        : state_(std::move(initial)), previous_input_(state_.text_allocate) {}

    using ManagementHandler = std::optional<Execution> (*)(const Command&, Replies&);
    void attach_management(ManagementHandler handler) {
        management_ = handler;
    }
    void attach_bus(can::Bus& bus, unsigned selected = 1) {
        selected_bus_ = selected;
        bus_ = &bus;
    }
    void attach_extensions(const CommandExtensions& extensions) {
        extensions_ = &extensions;
    }
    void clear_previous_command() {
        previous_input_.clear();
    }
    void attach_clock(can::Clock& clock) {
        clock_ = &clock;
    }
    void attach_waiter(can::DeadlineWaiter& waiter) {
        waiter_ = &waiter;
    }

    void attach_periodic(PeriodicService& periodic) {
        periodic_ = &periodic;
    }
    void attach_storage(config::Store& storage) {
        storage_ = &storage;
    }
    void attach_user_byte_storage(config::UserByteStore& storage) {
        user_byte_storage_ = &storage;
    }
    void attach_identity_storage(config::IdentityStore& storage) {
        identity_storage_ = &storage;
    }
    void attach_protocol_storage(config::ProtocolStore& storage) {
        protocol_storage_ = &storage;
    }

    void attach_runtime_defaults(RuntimeDefaults defaults) {
        runtime_defaults_ = defaults;
    }
    [[nodiscard]] bool execute(std::string_view command, Output& output,
                               OperationControl* control = nullptr);
    [[nodiscard]] bool error(Output& output, std::string_view text = "?") const;
    [[nodiscard]] const State& state() const {
        return state_;
    }

    [[nodiscard]] bool load_saved_protocol();

    [[nodiscard]] PeriodicMessages& periodic_messages() {
        return state_.periodic;
    }
    [[nodiscard]] const PeriodicMessages& periodic_messages() const {
        return state_.periodic;
    }

    void reset_periodic_messages();

    static void periodic_reset_callback(void* owner) {
        if (owner != nullptr) {
            static_cast<Interpreter*>(owner)->reset_periodic_messages();
        }
    }

  private:
    [[nodiscard]] bool update_hardware_filter(std::string_view token);
    [[nodiscard]] bool execute_batch(std::string_view command, Replies& replies,
                                     OperationControl* control);
    void record_storage_result(const Execution& result, std::string_view token);
    [[nodiscard]] Execution dispatch_request_operation(std::string_view token, Replies& replies,
                                                       OperationControl* control);
    [[nodiscard]] std::optional<Execution> reopen_hardware_filter(Replies& replies);
    [[nodiscard]] std::optional<Execution>
    dispatch_factory_commands(std::string_view token, Replies& replies, OperationControl* control);

    [[nodiscard]] std::optional<Execution> dispatch_management(const Command& command,
                                                               Replies& replies, bool in_batch);
    [[nodiscard]] std::optional<Execution>
    switch_bus(unsigned index, can::PhysicalSelection selection, Replies& replies);
    void reset_bus_settings();
    [[nodiscard]] Execution select_native(std::uint32_t number, Replies& replies);
    [[nodiscard]] std::optional<Execution> prepare_native_bus(const ProtocolPreset& preset,
                                                              Replies& replies);
    unsigned selected_bus_{1};
    [[nodiscard]] Execution select_bus(std::string_view token, Replies& replies);
    void invalidate_transport_history();
    [[nodiscard]] const PeriodicPolicy* periodic_policy() const;
    [[nodiscard]] std::optional<Execution> apply_filter_chain(std::string_view token,
                                                              Replies& replies);
    [[nodiscard]] std::optional<Execution> apply_hardware_filter_lifecycle(std::string_view token,
                                                                           Replies& replies);
    [[nodiscard]] std::optional<Execution> apply_protocol_lifecycle(std::string_view token,
                                                                    Replies& replies);
    [[nodiscard]] Execution apply_request_lifecycle(std::string_view token, Replies& replies,
                                                    OperationControl* control);
    [[nodiscard]] Execution dispatch(std::string_view command, Replies& replies, bool in_batch,
                                     OperationControl* control);
    [[nodiscard]] std::optional<Execution> dispatch_storage(const Command& command,
                                                            std::string_view token,
                                                            Replies& replies,
                                                            OperationControl* control);
    [[nodiscard]] std::optional<Execution> dispatch_transport(std::string_view token,
                                                              Replies& replies);
    void note_validated_response(bool observed);
    [[nodiscard]] bool execute_line(std::string_view command, Output& output,
                                    OperationControl* control);
    ManagementHandler management_{nullptr};
    can::Bus* bus_{nullptr};
    const CommandExtensions* extensions_{nullptr};
    can::Clock* clock_{nullptr};
    can::DeadlineWaiter* waiter_{nullptr};
    PeriodicService* periodic_{nullptr};
    config::Store* storage_{nullptr};
    config::UserByteStore* user_byte_storage_{nullptr};
    config::IdentityStore* identity_storage_{nullptr};
    config::ProtocolStore* protocol_storage_{nullptr};
    bool previous_batch_ok_{false};
    State state_{};
    CheckedText previous_input_;
    RuntimeDefaults runtime_defaults_{};
    RequestTiming request_timing_;
    bool filter_reopen_pending_{false};
};

}

#endif
