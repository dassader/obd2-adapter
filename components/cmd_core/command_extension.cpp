#include "cmd_core/command_extension.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>

namespace obd2::cmd {
namespace {
bool valid_syntax(const ExtensionSyntax& kSyntax) {
    return kSyntax.line_bytes != 0 && kSyntax.input_timeout_us != 0 &&
           std::ranges::all_of(kSyntax.prefix,
                               [](char byte) { return byte >= 'A' && byte <= 'Z'; }) &&
           kSyntax.prefix != CommandPrefix{'A', 'T'} && kSyntax.prefix != CommandPrefix{'S', 'T'};
}
}
bool CommandExtensions::valid() const {
    for (std::size_t index = 0; index < extensions_.size(); ++index) {
        if (extensions_[index] == nullptr) {
            return false;
        }
        const auto kSyntax = extensions_[index]->syntax();
        if (!valid_syntax(kSyntax)) {
            return false;
        }
        if (std::ranges::any_of(extensions_.first(index), [kSyntax](const auto* previous) {
                return previous->syntax().prefix == kSyntax.prefix;
            })) {
            return false;
        }
    }
    return true;
}
CommandExtension* CommandExtensions::find(CommandPrefix prefix) const {
    const auto kFound = std::ranges::find_if(extensions_, [prefix](const auto* extension) {
        return extension->syntax().prefix == prefix;
    });
    return kFound == extensions_.end() ? nullptr : *kFound;
}
bool CommandExtensions::permits_extension(const CommandExtension& target) const {
    return std::ranges::all_of(extensions_, [&target](const auto* extension) {
        return extension == &target || !extension->owns_bus();
    });
}
bool CommandExtensions::permits_command(std::string_view command, const State& state) const {
    return std::ranges::all_of(extensions_, [command, &state](const auto* extension) {
        return !extension->owns_bus() || extension->permits_command(command, state);
    });
}
bool CommandExtensions::owns_bus() const {
    return std::ranges::any_of(extensions_,
                               [](const auto* extension) { return extension->owns_bus(); });
}
bool CommandExtensions::binding_busy() const {
    return std::ranges::any_of(extensions_,
                               [](const auto* extension) { return extension->binding_busy(); });
}
bool CommandExtensions::consume_input(std::span<const char> bytes) const {
    return std::ranges::any_of(
        extensions_, [bytes](auto* extension) { return extension->consume_input(bytes); });
}
void CommandExtensions::binding_changed() const {
    for (auto* extension : extensions_) {
        extension->binding_changed();
    }
}
void CommandExtensions::detach() const {
    for (auto* extension : extensions_) {
        extension->detach();
    }
}
}
