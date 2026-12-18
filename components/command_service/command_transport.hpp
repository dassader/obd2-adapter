#ifndef OBD2_COMMAND_TRANSPORT_HPP
#define OBD2_COMMAND_TRANSPORT_HPP

#include "esp_err.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace obd2 {
using ReceiveBytes = bool (*)(std::span<const char> bytes);

class CommandTransport {
  public:
    CommandTransport() = default;
    CommandTransport(const CommandTransport&) = delete;
    CommandTransport& operator=(const CommandTransport&) = delete;
    CommandTransport(CommandTransport&&) = delete;
    CommandTransport& operator=(CommandTransport&&) = delete;
    virtual ~CommandTransport() = default;
    [[nodiscard]] virtual esp_err_t start(ReceiveBytes handler) = 0;
    [[nodiscard]] virtual std::uint32_t session() const = 0;
    [[nodiscard]] virtual esp_err_t write(std::string_view text, std::uint32_t session) = 0;

    [[nodiscard]] virtual std::uint32_t input_queue_wait_ms() const = 0;
};

[[nodiscard]] CommandTransport& selected_command_transport();
}
#endif
