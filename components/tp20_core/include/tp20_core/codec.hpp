#ifndef OBD2_TP20_CORE_CODEC_HPP
#define OBD2_TP20_CORE_CODEC_HPP
#include "can_core/bus.hpp"
#include "tp20_core/wire_format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::tp20 {
inline constexpr std::size_t kMessageBytes = 4095;
inline constexpr std::size_t kContexts = 4;
inline constexpr std::size_t kReceiveSlots = 4;
inline constexpr std::size_t kBlockFrames = 15;
inline constexpr std::size_t kLineBytes = 16384;
inline constexpr std::size_t kOutputBytes = 32768;
inline constexpr std::uint32_t kBitrate = 500000;
inline constexpr std::string_view kProfile = "TP20_C6_ISR_1";

enum class CommandKind : std::uint8_t {
    kIdentity,
    kOpen,
    kSelect,
    kStatus,
    kClose,
    kCloseAll,
    kExchange,
    kSend,
    kReceive,
    kDone,
    kProbe,
    kProbePeriod,
    kParameters,
    kHostTimeout,
    kReset
};
enum class ParseError : std::uint8_t { kNone, kCommand, kArgument, kUnit, kParameter, kPayload };
struct Command {
    CommandKind kind{CommandKind::kIdentity};
    std::uint32_t argument{};

    std::string_view payload;
    bool setter{false};
};
struct ParsedCommand {
    Command command{};
    ParseError error{ParseError::kNone};
};

[[nodiscard]] ParsedCommand parse_command(std::string_view text);
[[nodiscard]] std::optional<std::uint32_t> hexadecimal(std::string_view text);
[[nodiscard]] std::uint64_t compact_time_us(std::uint8_t code);

class Parameters {
  public:
    Parameters() = default;
    explicit Parameters(const can::Frame& frame);
    void set_tuple(std::uint32_t tuple);
    [[nodiscard]] const std::array<std::uint8_t, kParameterFrameBytes>& encoded() const {
        return bytes_;
    }
    [[nodiscard]] std::uint8_t block_size() const {
        return bytes_.at(kParameterBlockIndex);
    }
    [[nodiscard]] std::uint8_t t1_code() const {
        return bytes_.at(kParameterT1Index);
    }
    [[nodiscard]] std::uint8_t t3_code() const {
        return bytes_.at(kParameterT3Index);
    }
    [[nodiscard]] bool valid() const;
    [[nodiscard]] std::uint64_t t1_us() const;
    [[nodiscard]] std::uint64_t t3_us() const;
    [[nodiscard]] bool same_tuple(const Parameters& other) const;
    [[nodiscard]] can::Frame reply(std::uint32_t identifier) const;

  private:
    std::array<std::uint8_t, kParameterFrameBytes> bytes_{kDefaultParameters};
};

[[nodiscard]] std::size_t frame_count(std::size_t length);
[[nodiscard]] std::optional<std::uint64_t> total_budget_us(std::size_t length,
                                                           const Parameters& parameters);
struct SetupRequest {
    std::uint8_t unit{};
    std::uint16_t receive_id{};
};
[[nodiscard]] can::Frame setup_frame(SetupRequest request);
struct SetupReply {
    std::uint16_t transmit_id{};
    std::uint16_t receive_id{};
};
[[nodiscard]] std::optional<SetupReply> decode_setup(const can::Frame& frame, SetupRequest request);

struct EncodedData {
    can::Frame frame;
    std::size_t consumed{};
    bool end{false};
    bool requests_ack{false};
};
struct DataPosition {
    std::size_t offset{};
    std::uint8_t sequence{};
    bool block_boundary{false};
};
[[nodiscard]] std::optional<EncodedData>
encode_data(std::uint16_t identifier, std::span<const std::uint8_t> payload, DataPosition position);
}

#endif
