#ifndef OBD2_CMD_CORE_INPUT_HPP
#define OBD2_CMD_CORE_INPUT_HPP
#include "can_core/cancellation.hpp"

#include <cstdint>
namespace obd2::cmd {
enum class InputResult : std::uint8_t { kByte, kEmpty, kDisconnected };
enum class StopReason : std::uint8_t { kNone, kCharacter, kDisconnected };

class Input {
  public:
    Input() = default;
    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;
    Input(Input&&) = delete;
    Input& operator=(Input&&) = delete;
    virtual ~Input() = default;
    [[nodiscard]] virtual InputResult read(char& byte) = 0;

    [[nodiscard]] virtual bool connected() const {
        return true;
    }
};
class OperationControl : public can::Cancellation {
  public:
    virtual void discard_reset_input() {}
    [[nodiscard]] virtual StopReason reason() const = 0;
    [[nodiscard]] virtual bool connected() const {
        return reason() != StopReason::kDisconnected;
    }
};
}
#endif
