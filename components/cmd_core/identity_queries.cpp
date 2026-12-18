#include "identity_queries.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/identity_store.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
Execution error(Replies& replies) {
    return {.kind = ReplyKind::kError, .delivered = replies.write(ReplyKind::kError, "?")};
}

Execution data(Replies& replies, std::string_view text) {
    return {.kind = ReplyKind::kData, .delivered = replies.write(ReplyKind::kData, text)};
}
}

std::optional<Execution> apply_identity_query(std::string_view command,
                                              config::IdentityStore* storage, Replies& replies) {
    std::optional<config::IdentitySlot> slot;
    if (command == "ATI") {
        slot = config::IdentitySlot::kAti;
    } else if (command == "STI") {
        slot = config::IdentitySlot::kSti;
    } else if (command == "STMFR") {
        slot = config::IdentitySlot::kManufacturer;
    } else if (command == "AT@1") {
        slot = config::IdentitySlot::kDescription;
    } else {
        return std::nullopt;
    }
    if (storage == nullptr) {

        return error(replies);
    }
    const auto kRead = storage->read_identity(*slot);
    const auto kResponse = config::identity_response(kRead, *slot);
    if (!kResponse || (*slot == config::IdentitySlot::kManufacturer && kResponse->empty())) {
        return error(replies);
    }

    return data(replies, *kResponse);
}
}
