#include "identifier_commands.hpp"

#include "cmd_core/command.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/read_state.hpp"
#include "config_core/store.hpp"

#include <cstddef>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
constexpr std::string_view kProgram = "AT@3";
constexpr std::string_view kProgramLower = "at@3";
Execution error(Replies& replies) {
    return {.kind = ReplyKind::kError, .delivered = replies.write(ReplyKind::kError, "?")};
}
bool program_prefix(std::string_view prefix) {
    std::size_t index = 0;
    for (const char kByte : prefix) {
        if (kByte == ' ') {
            continue;
        }
        if (index == kProgram.size() ||
            (kByte != kProgram.at(index) && kByte != kProgramLower.at(index))) {
            return false;
        }
        ++index;
    }
    return index == kProgram.size();
}
std::optional<config::Identifier> program_argument(std::string_view original) {
    if (original.size() < kProgram.size() + config::kIdentifierSize) {
        return std::nullopt;
    }

    const auto kStart = original.size() - config::kIdentifierSize;
    if (!program_prefix(original.substr(0, kStart))) {
        return std::nullopt;
    }
    const auto kArgument = original.substr(kStart);

    return config::identifier(kArgument);
}
Execution read_identifier(config::Store* storage, Replies& replies) {
    if (storage == nullptr) {
        return error(replies);
    }
    const auto kRecord = storage->read_identifier();
    if (kRecord.state != config::ReadState::kPresent || !config::valid_identifier(kRecord.value)) {

        return error(replies);
    }
    const std::string_view kIdentifier{kRecord.value.bytes.data(), kRecord.value.bytes.size()};
    return {.kind = ReplyKind::kData, .delivered = replies.write(ReplyKind::kData, kIdentifier)};
}
Execution program_identifier(const Command& command, config::Store* storage, Replies& replies) {
    const auto kIdentifier = program_argument(command.original());
    if (!kIdentifier || storage == nullptr ||
        storage->program_identifier(*kIdentifier) != config::ProgramResult::kStored) {
        return error(replies);
    }
    return {.kind = ReplyKind::kOk, .delivered = replies.write(ReplyKind::kOk, "OK")};
}
}
std::optional<Execution> apply_identifier(const Command& command, config::Store* storage,
                                          Replies& replies) {
    if (command.canonical() == "AT@2") {
        return read_identifier(storage, replies);
    }
    if (command.canonical().starts_with(kProgram)) {
        return program_identifier(command, storage, replies);
    }
    return std::nullopt;
}
}
