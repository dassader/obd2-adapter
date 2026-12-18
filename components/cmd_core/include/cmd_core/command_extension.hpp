#ifndef OBD2_CMD_CORE_COMMAND_EXTENSION_HPP
#define OBD2_CMD_CORE_COMMAND_EXTENSION_HPP

#include "cmd_core/input.hpp"
#include "cmd_core/output.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace obd2::cmd {
struct State;
inline constexpr std::size_t kCommandPrefixBytes = 2;
using CommandPrefix = std::array<char, kCommandPrefixBytes>;

struct ExtensionSyntax {
    CommandPrefix prefix{};
    std::size_t line_bytes{};
    std::uint64_t input_timeout_us{};
};

class CommandExtension {
  public:
    CommandExtension() = default;
    CommandExtension(const CommandExtension&) = delete;
    CommandExtension& operator=(const CommandExtension&) = delete;
    CommandExtension(CommandExtension&&) = delete;
    CommandExtension& operator=(CommandExtension&&) = delete;
    virtual ~CommandExtension() = default;
    [[nodiscard]] virtual ExtensionSyntax syntax() const = 0;
    [[nodiscard]] virtual bool execute(std::string_view command, Input& input, Output& output,
                                       const State& state) = 0;
    [[nodiscard]] virtual bool owns_bus() const = 0;

    [[nodiscard]] virtual bool permits_command(std::string_view command,
                                               const State& state) const = 0;
    [[nodiscard]] virtual bool binding_busy() const {
        return owns_bus();
    }
    virtual void binding_changed() {}
    virtual void detach() = 0;
    [[nodiscard]] virtual bool consume_input(std::span<const char> bytes) = 0;
};

class CommandExtensions {
  public:
    explicit CommandExtensions(std::span<CommandExtension* const> extensions)
        : extensions_(extensions) {}
    [[nodiscard]] bool valid() const;
    [[nodiscard]] CommandExtension* find(CommandPrefix prefix) const;
    [[nodiscard]] bool permits_extension(const CommandExtension& target) const;
    [[nodiscard]] bool permits_command(std::string_view command, const State& state) const;
    [[nodiscard]] bool owns_bus() const;
    [[nodiscard]] bool consume_input(std::span<const char> bytes) const;
    [[nodiscard]] bool binding_busy() const;
    void binding_changed() const;
    void detach() const;

  private:
    std::span<CommandExtension* const> extensions_;
};
}
#endif
