#ifndef OBD2_CMD_CORE_IDENTITY_QUERIES_HPP
#define OBD2_CMD_CORE_IDENTITY_QUERIES_HPP

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "config_core/identity_store.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {

[[nodiscard]] std::optional<Execution>
apply_identity_query(std::string_view command, config::IdentityStore* storage, Replies& replies);

}

#endif
