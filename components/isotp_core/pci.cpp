#include "isotp_core/pci.hpp"

#include "can_core/bus.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
namespace obd2::isotp {
namespace {
constexpr std::uint8_t kNibbleBits = 4;
constexpr std::uint8_t kByteBits = 8;
constexpr std::uint8_t kNibbleMask = 0xF;
constexpr std::uint8_t kConsecutiveType = 2;
constexpr std::uint8_t kFlowType = 3;
constexpr std::uint8_t kFirstHeaderSize = 2;
constexpr std::uint8_t kExtendedFirstHeaderSize = 6;
constexpr std::uint8_t kFlowSize = 3;
constexpr std::uint32_t kMaximumShortLength = 0xFFF;
constexpr std::uint8_t kSingleCapacity = can::kMaximumDataLength - 1;
std::optional<Pci> single(const can::Frame& frame, std::uint8_t offset, ZeroSingle zero) {
    const auto kLength = static_cast<std::uint8_t>(frame.data.at(offset) & kNibbleMask);
    const auto kData = static_cast<std::uint8_t>(offset + 1);
    if ((kLength == 0 && zero == ZeroSingle::kReject) || kLength > frame.dlc - kData) {
        return std::nullopt;
    }
    return Pci{.kind = Kind::kSingle,
               .message_length = kLength,
               .data_offset = kData,
               .data_size = kLength};
}
std::optional<Pci> first(const can::Frame& frame, std::uint8_t offset) {

    if (frame.dlc != can::kMaximumDataLength) {
        return std::nullopt;
    }
    if (frame.dlc < offset + kFirstHeaderSize) {
        return std::nullopt;
    }
    std::uint32_t length = ((std::uint32_t{frame.data.at(offset)} & kNibbleMask) << kByteBits) |
                           frame.data.at(offset + 1);
    const bool kExtended = length == 0;
    const auto kHeaderSize = kExtended ? kExtendedFirstHeaderSize : kFirstHeaderSize;
    if (frame.dlc < offset + kHeaderSize) {
        return std::nullopt;
    }
    if (kExtended) {
        for (auto index = kFirstHeaderSize; index < kExtendedFirstHeaderSize; ++index) {
            length = (length << kByteBits) | frame.data.at(offset + index);
        }
    }
    if (length <= std::uint32_t{kSingleCapacity} - offset ||
        (kExtended && length <= kMaximumShortLength)) {
        return std::nullopt;
    }
    const auto kData = static_cast<std::uint8_t>(offset + kHeaderSize);
    return Pci{.kind = Kind::kFirst,
               .message_length = length,
               .data_offset = kData,
               .data_size = static_cast<std::uint8_t>(frame.dlc - kData),
               .extended_length = kExtended};
}
std::optional<Pci> flow(const can::Frame& frame, std::uint8_t offset) {
    const auto kStatus = static_cast<std::uint8_t>(frame.data.at(offset) & kNibbleMask);
    if (frame.dlc < offset + kFlowSize ||
        kStatus > static_cast<std::uint8_t>(FlowStatus::kOverflow)) {
        return std::nullopt;
    }
    return Pci{.kind = Kind::kFlow,
               .flow_status = static_cast<FlowStatus>(kStatus),
               .block_size = frame.data.at(offset + 1),
               .separation_time = frame.data.at(offset + kFirstHeaderSize)};
}
}
std::optional<Pci> decode(const can::Frame& frame, bool address_extension, ZeroSingle zero) {
    const auto kOffset = static_cast<std::uint8_t>(address_extension);
    if (!can::valid_frame(frame) || frame.remote || frame.dlc <= kOffset) {
        return std::nullopt;
    }
    const auto kType = frame.data.at(kOffset) >> kNibbleBits;
    switch (kType) {
    case 0:
        return single(frame, kOffset, zero);
    case 1:
        return first(frame, kOffset);
    case kConsecutiveType: {
        const auto kData = static_cast<std::uint8_t>(kOffset + 1);
        return Pci{.kind = Kind::kConsecutive,
                   .data_offset = kData,
                   .data_size = static_cast<std::uint8_t>(frame.dlc - kData),
                   .sequence = static_cast<std::uint8_t>(frame.data.at(kOffset) & kNibbleMask)};
    }
    case kFlowType:
        return flow(frame, kOffset);
    default:
        return std::nullopt;
    }
}
std::optional<can::Frame> single_frame(std::span<const std::uint8_t> data,
                                       std::optional<std::uint8_t> address,
                                       std::optional<std::uint8_t> filler) {
    const auto kOffset = static_cast<std::uint8_t>(address.has_value());
    if (data.empty() || data.size() > static_cast<std::size_t>(kSingleCapacity - kOffset)) {
        return std::nullopt;
    }
    can::Frame frame{};
    if (filler) {
        frame.data.fill(*filler);
    }
    if (address) {
        frame.data.at(0) = *address;
    }
    frame.data.at(kOffset) = static_cast<std::uint8_t>(data.size());
    auto index = std::size_t{kOffset} + 1;
    for (const auto kByte : data) {
        frame.data.at(index++) = kByte;
    }
    frame.dlc = filler ? static_cast<std::uint8_t>(can::kMaximumDataLength)
                       : static_cast<std::uint8_t>(kOffset + 1 + data.size());
    return frame;
}
}
