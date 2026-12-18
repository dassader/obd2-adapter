#ifndef OBD2_CONFIG_NVS_NVS_STORE_HPP
#define OBD2_CONFIG_NVS_NVS_STORE_HPP
#include "config_core/identity_store.hpp"
#include "config_core/store.hpp"
#include "config_core/user_byte_store.hpp"

#include <cstdint>
namespace obd2::config {

class NvsStore final : public Store, public UserByteStore, public IdentityStore {
  public:
    [[nodiscard]] UserByteRead read_user_byte() override;
    [[nodiscard]] WriteResult store_user_byte(std::uint8_t value) override;
    [[nodiscard]] IdentifierRead read_identifier() override;
    [[nodiscard]] ProgramResult program_identifier(const Identifier& identifier) override;
    [[nodiscard]] IdentityTextRead read_identity(IdentitySlot slot) override;
    [[nodiscard]] IdentityWriteResult store_identity(IdentitySlot slot,
                                                     const IdentityText& text) override;
};
}
#endif
