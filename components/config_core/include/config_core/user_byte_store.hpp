#ifndef OBD2_CONFIG_CORE_USER_BYTE_STORE_HPP
#define OBD2_CONFIG_CORE_USER_BYTE_STORE_HPP
#include "config_core/read_state.hpp"

#include <cstdint>
namespace obd2::config {
struct UserByteRead {
    ReadState state{ReadState::kUnavailable};
    std::uint8_t value{};
};
enum class WriteResult : std::uint8_t { kStored, kUnavailable };

inline constexpr std::uint8_t kUnsetUserByteResponse = 0x00;
class UserByteStore {
  public:
    UserByteStore() = default;
    UserByteStore(const UserByteStore&) = delete;
    UserByteStore& operator=(const UserByteStore&) = delete;
    UserByteStore(UserByteStore&&) = delete;
    UserByteStore& operator=(UserByteStore&&) = delete;
    virtual ~UserByteStore() = default;
    [[nodiscard]] virtual UserByteRead read_user_byte() = 0;

    [[nodiscard]] virtual WriteResult store_user_byte(std::uint8_t value) = 0;
};
}
#endif
