#ifndef OBD2_CONFIG_NVS_PROTOCOL_STORE_HPP
#define OBD2_CONFIG_NVS_PROTOCOL_STORE_HPP

#include "config_core/protocol_store.hpp"

namespace obd2::config {

class NvsProtocolStore final : public ProtocolStore {
  public:
    [[nodiscard]] ProtocolRead read_protocol() override;
    [[nodiscard]] ProtocolWriteResult store_protocol(const ProtocolRecord& record) override;
    [[nodiscard]] ProtocolWriteResult clear_protocol() override;
};

}

#endif
