#ifndef OBD2_SESSION_SETTINGS_HPP
#define OBD2_SESSION_SETTINGS_HPP

#include "config_core/identity_store.hpp"
#include "config_core/protocol_store.hpp"
#include "config_core/read_state.hpp"

#include <array>
#include <cstddef>
#include <optional>

namespace obd2 {
// Diagnostic clients may save their protocol or identity during initialization.
// Keep these values for resets on this connection without touching adapter NVS.
class SessionSettings final : public config::ProtocolStore, public config::IdentityStore {
  public:
    explicit SessionSettings(config::IdentityStore& board) : board_(&board) {}
    config::ProtocolRead read_protocol() override {
        return protocol_;
    }
    config::ProtocolWriteResult store_protocol(const config::ProtocolRecord& record) override {
        protocol_ = {.state = config::ReadState::kPresent, .value = record};
        return config::ProtocolWriteResult::kStored;
    }
    config::ProtocolWriteResult clear_protocol() override {
        protocol_ = {.state = config::ReadState::kUnset};
        return config::ProtocolWriteResult::kStored;
    }
    config::IdentityTextRead read_identity(config::IdentitySlot slot) override {
        const auto& local = overrides_.at(static_cast<std::size_t>(slot));
        if (local) {
            return {.state = config::ReadState::kPresent, .value = *local};
        }
        return board_->read_identity(slot);
    }
    config::IdentityWriteResult store_identity(config::IdentitySlot slot,
                                               const config::IdentityText& text) override {
        overrides_.at(static_cast<std::size_t>(slot)) = text;
        return config::IdentityWriteResult::kStored;
    }

  private:
    static constexpr auto kSlots =
        static_cast<std::size_t>(config::IdentitySlot::kManufacturer) + 1;
    config::IdentityStore* board_;
    std::array<std::optional<config::IdentityText>, kSlots> overrides_;
    config::ProtocolRead protocol_{.state = config::ReadState::kUnset};
};
}
#endif
