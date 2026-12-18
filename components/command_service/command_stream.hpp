#ifndef OBD2_COMMAND_STREAM_HPP
#define OBD2_COMMAND_STREAM_HPP

#include "cmd_core/input.hpp"
#include "cmd_core/output.hpp"
#include "command_transport.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2 {
inline constexpr std::size_t kPacketCapacity = 512;
enum class InputKind : std::uint8_t { kBytes, kPeriodicWake };
struct InputPacket {
    std::array<char, kPacketCapacity> bytes{};
    std::size_t length{};
    std::uint32_t session{};
    InputKind kind{InputKind::kBytes};
};

class CommandOutput final : public cmd::Output {
  public:
    CommandOutput(CommandTransport& transport, std::uint32_t session)
        : transport_(&transport), session_(session) {}
    [[nodiscard]] bool write(std::span<const char> bytes) override;
    [[nodiscard]] bool flush() override;

  private:
    static constexpr std::size_t kChunkBytes = 512;
    CommandTransport* transport_;
    std::uint32_t session_;
    std::array<char, kChunkBytes> pending_{};
    std::size_t length_{};
};

class CommandInput final : public cmd::Input {
  public:
    CommandInput(QueueHandle_t queue, const InputPacket& first, const CommandTransport& transport)
        : queue_(queue), packet_(first), session_(first.session), transport_(&transport) {}
    [[nodiscard]] bool connected() const override;
    [[nodiscard]] cmd::InputResult read(char& byte) override;

  private:
    std::optional<cmd::InputResult> next_packet();
    QueueHandle_t queue_;
    InputPacket packet_;
    std::uint32_t session_;
    const CommandTransport* transport_;
    std::size_t offset_{};
};
}
#endif
