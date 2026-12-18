#include "identity_commands.hpp"

#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/identity_store.hpp"

#include <cstddef>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
struct IdentityCommand {
    std::string_view token;
    config::IdentitySlot slot;
};
constexpr IdentityCommand kAti{.token = "STSATI", .slot = config::IdentitySlot::kAti};
constexpr IdentityCommand kDescription{.token = "STS@1",
                                       .slot = config::IdentitySlot::kDescription};

char uppercase(char byte) noexcept {
    return byte >= 'a' && byte <= 'z' ? static_cast<char>(byte - 'a' + 'A') : byte;
}

std::size_t skip_spaces(std::string_view text, std::size_t index) {
    while (index < text.size() && text.at(index) == ' ') {
        ++index;
    }
    return index;
}
std::optional<std::string_view> argument_after(const Command& command, std::string_view token) {
    const auto kOriginal = command.original();
    std::size_t index = 0;
    for (const char kTokenByte : token) {
        index = skip_spaces(kOriginal, index);
        if (index == kOriginal.size() || uppercase(kOriginal.at(index)) != kTokenByte) {
            return std::nullopt;
        }
        ++index;
    }
    index = skip_spaces(kOriginal, index);
    auto argument = kOriginal.substr(index);
    while (!argument.empty() && argument.back() == ' ') {
        argument.remove_suffix(1);
    }
    return argument;
}

Execution answer(Replies& replies, bool stored) {
    const auto kKind = stored ? ReplyKind::kOk : ReplyKind::kError;
    return {.kind = kKind, .delivered = replies.write(kKind, stored ? "OK" : "?")};
}

std::optional<Execution> set_identity(const IdentityCommand& identity, const Command& command,
                                      config::IdentityStore* storage, Replies& replies) {
    const auto kArgument = argument_after(command, identity.token);
    const auto kText =
        kArgument ? config::identity_text(*kArgument, config::identity_text_max(identity.slot))
                  : std::nullopt;
    if (!kText || storage == nullptr) {
        return answer(replies, false);
    }

    return answer(replies, storage->store_identity(identity.slot, *kText) ==
                               config::IdentityWriteResult::kStored);
}
}
std::optional<Execution> apply_identity(const Command& command, config::IdentityStore* storage,
                                        Replies& replies) {
    const auto kToken = command.canonical();
    if (kToken.starts_with(kAti.token)) {
        return set_identity(kAti, command, storage, replies);
    }
    if (kToken.starts_with(kDescription.token)) {
        return set_identity(kDescription, command, storage, replies);
    }
    return std::nullopt;
}
}
