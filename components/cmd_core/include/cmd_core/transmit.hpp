#ifndef OBD2_CMD_CORE_TRANSMIT_HPP
#define OBD2_CMD_CORE_TRANSMIT_HPP

#include "can_core/bus.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
inline constexpr std::size_t kRequestHexDigitsPerByte = 2;
inline constexpr std::uint8_t kDefaultCanPriority = 0x18;
inline constexpr std::uint32_t kHeaderDataMask = 0xFFFFFF;
inline constexpr std::uint32_t kPriorityMask = 0x1F;
inline constexpr unsigned int kPriorityShift = 24;

inline constexpr std::uint32_t kDefaultStandardHeader = 0x7DF;
inline constexpr std::uint32_t kDefaultExtendedHeader = 0x18DB33F1;

struct TransmitHeader {

    std::optional<std::uint32_t> low24;
    std::uint8_t priority{kDefaultCanPriority};
};
struct RawRequest {
    can::Frame frame{};
    std::optional<std::uint8_t> response_count;
};

struct RequestView {
    std::uint32_t id{};
    bool extended{false};
    std::string_view hex_data;
    std::optional<std::uint8_t> response_count;
};

[[nodiscard]] inline std::size_t request_size(const RequestView& request) {
    return request.hex_data.size() / kRequestHexDigitsPerByte;
}

[[nodiscard]] std::optional<std::uint32_t> transmit_identifier(const TransmitHeader& header,
                                                               bool extended);
[[nodiscard]] std::optional<RawRequest> raw_request(std::string_view canonical,
                                                    const TransmitHeader& header, bool extended);
[[nodiscard]] bool valid_request_text(std::string_view canonical);
[[nodiscard]] std::optional<RequestView> request_view(std::string_view canonical,
                                                      const TransmitHeader& header, bool extended);
[[nodiscard]] std::optional<can::Frame>
request_chunk(const RequestView& request, std::size_t offset,
              std::size_t maximum = can::kMaximumDataLength);
}
#endif
