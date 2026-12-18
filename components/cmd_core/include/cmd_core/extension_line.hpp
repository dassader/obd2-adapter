#ifndef OBD2_CMD_CORE_EXTENSION_LINE_HPP
#define OBD2_CMD_CORE_EXTENSION_LINE_HPP

#include "can_core/clock.hpp"
#include "cmd_core/command_extension.hpp"

#include <cstddef>
#include <cstdint>

namespace obd2::cmd {
enum class LineControl : std::uint8_t { kContinue, kIgnore, kPrompt, kResetPrompt };

class ExtensionLine {
  public:
    ExtensionLine(const CommandExtensions& extensions, const can::Clock& clock)
        : extensions_(&extensions), clock_(&clock) {}
    [[nodiscard]] LineControl control(char byte);
    void observe(char byte);
    void reset();
    void completed(CommandExtension& extension);
    void resynchronize(CommandExtension& extension);
    [[nodiscard]] CommandExtension* target(bool empty_command) const;
    [[nodiscard]] bool selected() const {
        return current_ != nullptr;
    }
    [[nodiscard]] bool invalid() const {
        return invalid_ || overflow_;
    }
    [[nodiscard]] bool expired() const;

  private:
    LineControl resync_control(char byte);
    void observe_prefix(char byte);
    const CommandExtensions* extensions_;
    const can::Clock* clock_;
    CommandExtension* current_{nullptr};
    CommandExtension* previous_{nullptr};
    CommandPrefix prefix_{};
    std::size_t prefix_length_{};
    std::size_t raw_length_{};
    std::uint64_t input_at_{};
    bool invalid_{false};
    bool overflow_{false};
    bool resync_{false};
    bool ignore_lf_{false};
};
}
#endif
