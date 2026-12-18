#ifndef OBD2_CONFIG_CORE_PROTOCOL_STORE_HPP
#define OBD2_CONFIG_CORE_PROTOCOL_STORE_HPP

#include "config_core/read_state.hpp"

#include <cstdint>

namespace obd2::config {

struct ProtocolRecord {
    std::uint8_t number{};
    bool automatic{false};
};

struct ProtocolRead {
    ReadState state{ReadState::kUnavailable};
    ProtocolRecord value{};
};

enum class ProtocolWriteResult : std::uint8_t { kStored, kUnavailable };

class ProtocolStore {
  public:
    ProtocolStore() = default;
    ProtocolStore(const ProtocolStore&) = delete;
    ProtocolStore& operator=(const ProtocolStore&) = delete;
    ProtocolStore(ProtocolStore&&) = delete;
    ProtocolStore& operator=(ProtocolStore&&) = delete;
    virtual ~ProtocolStore() = default;

    [[nodiscard]] virtual ProtocolRead read_protocol() = 0;

    [[nodiscard]] virtual ProtocolWriteResult store_protocol(const ProtocolRecord& record) = 0;

    [[nodiscard]] virtual ProtocolWriteResult clear_protocol() = 0;
};

}

#endif
