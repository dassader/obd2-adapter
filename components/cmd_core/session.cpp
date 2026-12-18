#include "cmd_core/session.hpp"

#include "cmd_core/command_extension.hpp"
#include "cmd_core/extension_line.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/interpreter.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <cstddef>
#include <span>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr char kCarriageReturn = '\r';
constexpr char kBackspace = '\b';
constexpr char kDelete = '\x7F';
constexpr char kFirstPrintable = ' ';
constexpr char kLastPrintable = '~';

class SpanInput final : public Input {
  public:
    explicit SpanInput(std::span<const char> bytes) : bytes_(bytes) {}
    InputResult read(char& byte) override {
        if (bytes_.empty()) {
            return InputResult::kEmpty;
        }
        byte = bytes_.front();
        bytes_ = bytes_.subspan(1);
        return InputResult::kByte;
    }

  private:
    std::span<const char> bytes_;
};
class StreamControl final : public OperationControl {
  public:
    explicit StreamControl(Input& input) : input_(&input) {}
    bool stop_requested() override {

        constexpr std::size_t kReadBudget = 64;
        for (std::size_t read = 0; reason_ == StopReason::kNone && read < kReadBudget; ++read) {
            char byte{};
            const auto kRead = input_->read(byte);
            if (kRead == InputResult::kEmpty) {
                break;
            }
            if (kRead == InputResult::kDisconnected) {
                reason_ = StopReason::kDisconnected;
            } else if (byte != '\n') {
                reason_ = StopReason::kCharacter;

                discard_reset_input();
            }
        }
        return reason_ != StopReason::kNone;
    }
    void discard_reset_input() override {

        constexpr std::size_t kResetReadBudget = 8192;
        for (std::size_t read = 0; read < kResetReadBudget; ++read) {
            char byte{};
            const auto kRead = input_->read(byte);
            if (kRead == InputResult::kDisconnected) {
                reason_ = StopReason::kDisconnected;
            }
            if (kRead != InputResult::kByte) {
                return;
            }
        }
    }
    [[nodiscard]] StopReason reason() const override {
        return reason_;
    }
    [[nodiscard]] bool connected() const override {
        return reason_ != StopReason::kDisconnected && input_->connected();
    }

  private:
    Input* input_;
    StopReason reason_{StopReason::kNone};
};
}

bool Session::receive(std::span<const char> bytes, Output& output) {
    SpanInput input{bytes};
    return receive(input, output);
}
bool Session::receive(Input& input, Output& output) {
    for (;;) {
        char byte{};
        const auto kRead = input.read(byte);
        if (kRead == InputResult::kEmpty) {
            return true;
        }
        if (kRead == InputResult::kDisconnected) {
            reset_input();
            return false;
        }
        if (!receive_byte(byte, input, output)) {
            reset_input();
            return false;
        }
    }
}

bool Session::echo(char byte, Output& output) const {
    if (!state().echo) {
        return true;
    }
    if (!output.write(std::span{&byte, 1})) {
        return false;
    }
    return byte != kCarriageReturn || !state().linefeeds || write_text(output, "\n");
}

bool Session::receive_extension_byte(char byte, Input& input, Output& output) {
    if (!echo(byte, output)) {
        return false;
    }
    if (byte == kCarriageReturn) {
        return finish_command(input, output);
    }
    if (!extension_line_.invalid()) {
        allocation_failed_ = allocation_failed_ || !input_.append(byte);
    }
    return true;
}
bool Session::receive_byte(char byte, Input& input, Output& output) {
    if (stpx_expected_digits_) {
        return receive_stpx_byte(byte, input, output);
    }
    const auto kControl = extension_line_.control(byte);
    if (kControl == LineControl::kResetPrompt) {
        input_.release();
        allocation_failed_ = false;
    }
    if (kControl == LineControl::kPrompt || kControl == LineControl::kResetPrompt) {
        return Replies{output, state()}.finish();
    }
    if (kControl == LineControl::kIgnore) {
        return true;
    }
    if (byte != kCarriageReturn) {
        extension_line_.observe(byte);
    }
    if (extension_line_.selected()) {
        return receive_extension_byte(byte, input, output);
    }
    return receive_builtin_byte(byte, input, output);
}
bool Session::receive_builtin_byte(char byte, Input& input, Output& output) {

    if (byte == '\n') {
        return true;
    }
    if (!echo(byte, output)) {
        return false;
    }
    if (byte == kCarriageReturn) {
        return finish_command(input, output);
    }
    if (byte == kBackspace) {
        if (!allocation_failed_) {
            input_.pop_back();
        }
    } else if ((byte >= kFirstPrintable && byte <= kLastPrintable) || byte == kDelete) {

        allocation_failed_ = allocation_failed_ || !input_.append(byte);
    }
    return true;
}

bool Session::finish_command(Input& input, Output& output) {
    if (stream_handler_ != nullptr && !allocation_failed_ && !extension_line_.invalid()) {
        if (const auto kHandled = stream_handler_(input_.view(), input, output)) {
            interpreter_->clear_previous_command();
            reset_input();
            return *kHandled;
        }
    }
    if (const auto kPending = begin_stpx(output)) {
        return *kPending;
    }
    if (auto* extension = extension_line_.target(input_.view().empty()); extension != nullptr) {
        return finish_extension_command(*extension, input, output);
    }
    extension_line_.reset();
    const bool kFailed = allocation_failed_;
    const auto kCommand = input_.view();

    input_.clear();
    allocation_failed_ = false;
    if (kFailed) {
        input_.release();
        return interpreter_->error(output, "OUT OF MEMORY");
    }
    StreamControl control{input};
    const bool kDelivered = output.flush() && interpreter_->execute(kCommand, output, &control);
    input_.release();
    return kDelivered;
}

void Session::reset_input() {
    stpx_expected_digits_.reset();
    stpx_data_offset_ = 0;
    stpx_invalid_ = false;
    input_.release();
    allocation_failed_ = false;
    extension_line_.reset();
}

bool Session::poll_input_timeout(Output& output) {
    if (!extension_line_.expired()) {
        return true;
    }
    auto* extension = extension_line_.target(false);
    const bool kDelivered = extension_input_error(output, true);
    reset_input();
    extension_line_.resynchronize(*extension);
    interpreter_->clear_previous_command();
    return kDelivered;
}

bool Session::extension_input_error(Output& output, bool timeout) const {
    std::string_view text = "OUT OF MEMORY";
    if (timeout) {
        text = "INPUT TIMEOUT";
    }
    if (extension_line_.invalid()) {
        text = "?";
    }
    Replies replies{output, state()};
    return replies.write(ReplyKind::kError, text) && replies.finish();
}

bool Session::finish_extension_command(CommandExtension& extension, Input& input, Output& output) {
    interpreter_->clear_previous_command();
    input_.compact_ascii_uppercase();
    const auto kNormalized = input_.view();
    bool delivered = false;
    if (extension_line_.invalid() || allocation_failed_) {
        delivered = extension_input_error(output, false);
    } else if (kNormalized.empty()) {
        delivered = Replies{output, state()}.finish();
    } else if (!extensions_->permits_extension(extension)) {
        delivered = interpreter_->error(output, "BUS BUSY");
    } else {
        delivered = output.flush() && extension.execute(kNormalized, input, output, state());
    }
    reset_input();
    extension_line_.completed(extension);
    return delivered;
}
}
