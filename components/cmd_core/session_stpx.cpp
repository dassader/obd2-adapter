#include "cmd_core/checked_text.hpp"
#include "cmd_core/command.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/session.hpp"
#include "cmd_core/stpx.hpp"

#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
constexpr std::string_view kPrefix = "STPX";
constexpr std::size_t kHexDigitsPerByte = 2;

bool stpx_line(std::string_view line) {
    std::size_t matched = 0;
    for (char byte : line) {
        if (byte == ' ') {
            continue;
        }
        byte = byte >= 'a' && byte <= 'z' ? static_cast<char>(byte - 'a' + 'A') : byte;
        if (byte != kPrefix.at(matched)) {
            return false;
        }
        if (++matched == kPrefix.size()) {
            return true;
        }
    }
    return false;
}
bool append_field(std::string_view field, CheckedText& destination) {
    if (field.starts_with("L:")) {
        return true;
    }
    for (const char kByte : field) {
        if (!destination.append(kByte)) {
            return false;
        }
    }
    return destination.append(',');
}
bool data_command(std::string_view token, CheckedText& destination) {
    if (!destination.assign(kPrefix)) {
        return false;
    }
    token.remove_prefix(kPrefix.size());
    while (!token.empty()) {
        const auto kDelimiter = token.find(',');
        const auto kField = token.substr(0, kDelimiter);
        if (!append_field(kField, destination)) {
            return false;
        }
        if (kDelimiter == std::string_view::npos) {
            break;
        }
        token.remove_prefix(kDelimiter + 1);
    }
    return destination.append('D') && destination.append(':');
}
}
std::optional<bool> Session::begin_stpx(Output& output) {
    if (allocation_failed_ || extension_line_.invalid() || !stpx_line(input_.view())) {
        return std::nullopt;
    }
    const Command kCommand{input_.view(), state().text_allocate};
    const auto kParameters = parse_stpx(kCommand.canonical());
    if (!kParameters || !kParameters->length) {
        return std::nullopt;
    }
    constexpr auto kMaximum = std::numeric_limits<std::size_t>::max() / kHexDigitsPerByte;
    const auto kLength = *kParameters->length;
    const bool kReady = kLength <= kMaximum - kCommand.canonical().size() &&
                        data_command(kCommand.canonical(), input_) &&
                        input_.reserve(input_.view().size() + (kLength * kHexDigitsPerByte));
    if (!kReady) {
        reset_input();
        interpreter_->clear_previous_command();
        return interpreter_->error(output, "OUT OF MEMORY");
    }
    stpx_expected_digits_ = static_cast<std::size_t>(kLength) * kHexDigitsPerByte;
    stpx_data_offset_ = input_.view().size();
    return write_text(output, "DATA>") && output.flush();
}
bool Session::receive_stpx_byte(char byte, Input& input, Output& output) {
    if (byte == '\n') {
        return true;
    }
    if (!echo(byte, output)) {
        return false;
    }
    if (byte == '\r') {
        return finish_stpx(input, output);
    }
    if (byte == ' ') {
        return true;
    }
    if (byte == '\b' && input_.view().size() > stpx_data_offset_) {
        input_.pop_back();
        return true;
    }
    if (!hex_digit(byte) ||
        input_.view().size() - stpx_data_offset_ >= stpx_expected_digits_.value_or(0)) {
        stpx_invalid_ = true;
        return true;
    }
    allocation_failed_ = allocation_failed_ || !input_.append(byte);
    return true;
}
bool Session::finish_stpx(Input& input, Output& output) {
    const bool kInvalid =
        stpx_invalid_ || allocation_failed_ ||
        input_.view().size() - stpx_data_offset_ != stpx_expected_digits_.value_or(0);
    stpx_expected_digits_.reset();
    if (kInvalid) {
        reset_input();
        interpreter_->clear_previous_command();
        return interpreter_->error(output, "?");
    }
    return finish_command(input, output);
}
}
