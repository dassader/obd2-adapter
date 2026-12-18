#ifndef OBD2_CMD_CORE_PROTOCOL_HPP
#define OBD2_CMD_CORE_PROTOCOL_HPP

#include "can_core/bus.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace obd2::cmd {
enum class NativePreset : std::uint8_t {
    kRaw11 = 31,
    kRaw29 = 32,
    kIso11At500K = 33,
    kIso29At500K = 34,
    kIso11At250K = 35,
    kIso29At250K = 36,

    kUser1 = 11,
    kUser2 = 12,

    kJ1939Standard = 41,
    kJ1939Extended = 42,
    kMsCanRaw11 = 51
};
enum class CanTransport : std::uint8_t { kRaw, kIsoTp };

using ReceiveIdWidth = can::ReceiveIdWidth;

struct ProtocolPreset {
    NativePreset id;
    CanTransport transport;
    bool extended;
    bool variable_dlc;

    std::optional<std::uint32_t> default_bitrate;

    bool j1939_protocol{false};

    ReceiveIdWidth receive_id_width{ReceiveIdWidth::kBoth};

    std::optional<std::uint32_t> display_bitrate{std::nullopt};
};

enum class ProtocolOrigin : std::uint8_t { kUnknown, kAt, kNative };
struct SelectedProtocol {
    ProtocolPreset preset{};
    can::BusOptions options{};

    bool timing_configured{true};
    ProtocolOrigin origin{ProtocolOrigin::kUnknown};
};

inline constexpr std::uint8_t kAtCan11At500K = 6;
inline constexpr std::uint8_t kAtCan29At500K = 7;
inline constexpr std::uint8_t kAtCan11At250K = 8;
inline constexpr std::uint8_t kAtCan29At250K = 9;
inline constexpr std::uint8_t kAtJ1939Protocol = 0x0A;
inline constexpr std::uint8_t kAtUser1Protocol = 0x0B;
inline constexpr std::uint8_t kAtUser2Protocol = 0x0C;
inline constexpr std::array kAtCanSearchOrder{kAtCan11At500K, kAtCan29At500K, kAtCan11At250K,
                                              kAtCan29At250K};

[[nodiscard]] std::optional<ProtocolPreset> native_preset(std::uint32_t number);

[[nodiscard]] ProtocolPreset legacy_j1939_atsp_preset();

[[nodiscard]] std::optional<ProtocolPreset> at_can_preset(std::uint8_t number);

struct UserCanOptions {
    std::uint8_t options{};
    std::uint8_t divisor{};
};

[[nodiscard]] std::optional<ProtocolPreset> user_can_preset(std::uint8_t number,
                                                            UserCanOptions config);

struct State;
void install_iso_selection_defaults(State& state);
void install_user_selection_defaults(State& state);

[[nodiscard]] std::optional<SelectedProtocol> preview_user_selection(const State& state,
                                                                     std::uint32_t clock_hz);

[[nodiscard]] bool refresh_user_selection(State& state, std::uint32_t clock_hz);
}
#endif
