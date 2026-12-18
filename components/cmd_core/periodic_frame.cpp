#include "can_core/bus.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/transmit.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
namespace {
constexpr std::size_t kStandardHeaderDigits = 3;
constexpr std::size_t kExtendedHeaderDigits = 8;
constexpr std::size_t kDigitsPerByte = 2;
bool decode_data(can::Frame& frame, std::string_view data) {
    for (std::size_t offset = 0; offset < data.size(); offset += kDigitsPerByte) {
        const auto kByte = hex_number(data.substr(offset, kDigitsPerByte));
        if (!kByte) {
            return false;
        }
        frame.data.at(frame.dlc) = static_cast<std::uint8_t>(*kByte);
        ++frame.dlc;
    }
    return true;
}

}
std::optional<can::Frame> periodic_frame(const PeriodicFrameText& text, bool extended) {

    const auto kHeaderDigits = extended ? kExtendedHeaderDigits : kStandardHeaderDigits;
    if (text.header.size() != kHeaderDigits || text.data.size() % kDigitsPerByte != 0) {
        return std::nullopt;
    }
    const auto kHeaderValue = hex_number(text.header);
    const auto kIdentifierMask = extended ? can::kExtendedIdMask : can::kStandardIdMask;
    if (!kHeaderValue || *kHeaderValue > kIdentifierMask ||
        text.data.size() / kDigitsPerByte > can::kMaximumDataLength) {
        return std::nullopt;
    }
    TransmitHeader header{.low24 =
                              *kHeaderValue & (extended ? kHeaderDataMask : can::kStandardIdMask)};
    if (extended) {
        header.priority =
            static_cast<std::uint8_t>((*kHeaderValue >> kPriorityShift) & kPriorityMask);
    }
    const auto kIdentifier = transmit_identifier(header, extended);
    if (!kIdentifier) {
        return std::nullopt;
    }
    can::Frame frame{.id = *kIdentifier, .extended = extended};
    return decode_data(frame, text.data) ? std::optional{frame} : std::nullopt;
}

}
