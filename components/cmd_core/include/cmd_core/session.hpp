#ifndef OBD2_CMD_CORE_SESSION_HPP
#define OBD2_CMD_CORE_SESSION_HPP

#include "cmd_core/checked_text.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/extension_line.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <span>
#include <string_view>

namespace obd2::cmd {

class Session {
  public:
    using StreamHandler = std::optional<bool> (*)(std::string_view, Input&, Output&);
    void attach_stream_handler(StreamHandler handler) {
        stream_handler_ = handler;
    }
    Session(Interpreter& interpreter, const CommandExtensions& extensions, const can::Clock& clock)
        : interpreter_(&interpreter), extensions_(&extensions),
          input_(interpreter.state().text_allocate), extension_line_(extensions, clock) {}

    [[nodiscard]] bool receive(std::span<const char> bytes, Output& output);
    [[nodiscard]] bool receive(Input& input, Output& output);

    void reset_input();
    [[nodiscard]] bool poll_input_timeout(Output& output);
    [[nodiscard]] const State& state() const {
        return interpreter_->state();
    }

  private:
    [[nodiscard]] std::optional<bool> begin_stpx(Output& output);
    [[nodiscard]] bool receive_stpx_byte(char byte, Input& input, Output& output);
    [[nodiscard]] bool finish_stpx(Input& input, Output& output);
    [[nodiscard]] bool receive_extension_byte(char byte, Input& input, Output& output);
    [[nodiscard]] bool finish_extension_command(CommandExtension& extension, Input& input,
                                                Output& output);
    [[nodiscard]] bool extension_input_error(Output& output, bool timeout) const;
    [[nodiscard]] bool receive_byte(char byte, Input& input, Output& output);
    [[nodiscard]] bool receive_builtin_byte(char byte, Input& input, Output& output);
    [[nodiscard]] bool finish_command(Input& input, Output& output);
    [[nodiscard]] bool echo(char byte, Output& output) const;

    Interpreter* interpreter_;
    const CommandExtensions* extensions_;
    CheckedText input_;
    bool allocation_failed_{false};
    ExtensionLine extension_line_;
    StreamHandler stream_handler_{nullptr};
    std::optional<std::size_t> stpx_expected_digits_;
    std::size_t stpx_data_offset_{};
    bool stpx_invalid_{false};
};

}

#endif
