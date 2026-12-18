#include "cmd_core/extension_line.hpp"

#include "cmd_core/command_extension.hpp"

namespace obd2::cmd {
LineControl ExtensionLine::resync_control(char byte) {
    if (byte == '\r') {
        resync_ = false;
        ignore_lf_ = true;
        return LineControl::kPrompt;
    }
    return LineControl::kIgnore;
}
LineControl ExtensionLine::control(char byte) {
    if (resync_) {
        return resync_control(byte);
    }
    if (ignore_lf_) {
        ignore_lf_ = false;
        if (byte == '\n') {
            return LineControl::kIgnore;
        }
    }
    if (byte == '\x03' && (current_ != nullptr || previous_ != nullptr)) {
        auto* owner = current_ != nullptr ? current_ : previous_;
        reset();
        previous_ = owner;
        return LineControl::kResetPrompt;
    }
    return LineControl::kContinue;
}
void ExtensionLine::observe_prefix(char byte) {
    if (byte == ' ' || byte == '\t' || prefix_length_ == prefix_.size()) {
        return;
    }
    const char kUpper = byte >= 'a' && byte <= 'z' ? static_cast<char>(byte - 'a' + 'A') : byte;
    prefix_.at(prefix_length_++) = kUpper;
    if (prefix_length_ == prefix_.size()) {
        current_ = extensions_->find(prefix_);
    }
}
void ExtensionLine::observe(char byte) {
    if (previous_ != nullptr && raw_length_ == 0 && byte == '\n') {
        current_ = previous_;
    }
    ++raw_length_;
    input_at_ = clock_->now_us();
    observe_prefix(byte);
    if (!overflow_ && (byte < ' ' || byte > '~') && byte != '\t') {
        invalid_ = true;
    }
    if (current_ != nullptr && raw_length_ > current_->syntax().line_bytes && !invalid_) {
        overflow_ = true;
    }
}
void ExtensionLine::reset() {
    current_ = nullptr;
    previous_ = nullptr;
    prefix_ = {};
    prefix_length_ = 0;
    raw_length_ = 0;
    input_at_ = 0;
    invalid_ = false;
    overflow_ = false;
    resync_ = false;
    ignore_lf_ = false;
}
void ExtensionLine::completed(CommandExtension& extension) {
    reset();
    previous_ = &extension;
    ignore_lf_ = true;
}
void ExtensionLine::resynchronize(CommandExtension& extension) {
    reset();
    previous_ = &extension;
    resync_ = true;
}
CommandExtension* ExtensionLine::target(bool empty_command) const {
    if (current_ != nullptr) {
        return current_;
    }
    return empty_command ? previous_ : nullptr;
}
bool ExtensionLine::expired() const {
    return current_ != nullptr &&
           clock_->now_us() - input_at_ >= current_->syntax().input_timeout_us;
}
}
