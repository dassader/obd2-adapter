#ifndef OBD2_TP20_WIRE_FORMAT_HPP
#define OBD2_TP20_WIRE_FORMAT_HPP
#include <array>
#include <cstddef>
#include <cstdint>
namespace obd2::tp20 {
inline constexpr std::uint32_t kSetupBaseId = 0x200;
inline constexpr std::uint16_t kDataBaseId = 0x300;
inline constexpr std::uint16_t kLastProposedId = 0x30F;
inline constexpr std::uint8_t kSetupRequest = 0xC0;
inline constexpr std::uint8_t kSetupResponse = 0xD0;
inline constexpr std::uint8_t kSetupRejectFirst = 0xD6;
inline constexpr std::uint8_t kSetupRejectLast = 0xD8;
inline constexpr std::uint8_t kParameterRequest = 0xA0;
inline constexpr std::uint8_t kParameterResponse = 0xA1;
inline constexpr std::uint8_t kChannelTest = 0xA3;
inline constexpr std::uint8_t kChannelTestReply = 0xA4;
inline constexpr std::uint8_t kDisconnect = 0xA8;
inline constexpr std::uint8_t kAcknowledgment = 0xB0;
inline constexpr std::uint8_t kNegativeAcknowledgment = 0x90;
inline constexpr std::uint8_t kOpcodeMask = 0xF0;
inline constexpr std::uint8_t kMaximumDataOpcode = 0x3F;
inline constexpr std::uint8_t kSetupFrameBytes = 7;
inline constexpr std::uint8_t kParameterFrameBytes = 6;
inline constexpr std::size_t kFirstDataHeaderBytes = 3;
inline constexpr std::uint16_t kPayloadLengthMask = 0x7FFF;
inline constexpr unsigned int kByteBits = 8;
inline constexpr std::size_t kParameterBlockIndex = 1;
inline constexpr std::size_t kParameterT1Index = 2;
inline constexpr std::size_t kParameterUnusedT2Index = 3;
inline constexpr std::size_t kParameterT3Index = 4;
inline constexpr std::size_t kParameterUnusedT4Index = 5;
inline constexpr std::uint8_t kUnusedParameter = 0xFF;
enum class HexWidth : std::uint8_t {
    kNibble = 1,
    kByte = 2,
    kIdentifier = 3,
    kWord = 4,
    kCounter = 8,
    kTime = 16
};
inline constexpr auto kByteHexDigits = HexWidth::kByte;
inline constexpr auto kWordHexDigits = HexWidth::kWord;
inline constexpr auto kCounterHexDigits = HexWidth::kCounter;
inline constexpr auto kTimeHexDigits = HexWidth::kTime;
inline constexpr auto kIdentifierHexDigits = HexWidth::kIdentifier;
inline constexpr std::uint16_t kDefaultHostWaitMs = 2500;
inline constexpr std::uint16_t kDefaultProbePeriodMs = 1000;
inline constexpr unsigned int kMaximumUnit = 255;
inline constexpr std::size_t kErrorRecords = 16;
inline constexpr std::size_t kIdentifierCount = 2048;
inline constexpr std::uint64_t kTimingSafetyFactor = 4;
inline constexpr std::uint32_t kDriverTimeoutMs = 20;
inline constexpr std::size_t kPayloadByteHexDigits = 2;
inline constexpr std::uint64_t kControlDeadlineDivisor = 2;
inline constexpr std::size_t kSetupRouteCount = 2;
inline constexpr std::size_t kPayloadLengthLowIndex = 2;
inline constexpr std::size_t kMaximumHexDigits = 16;
inline constexpr std::uint16_t kMinimumProbePeriodMs = 100;
inline constexpr std::size_t kSetupProtocolIndex = 6;
inline constexpr std::size_t kSetupReceiveLowIndex = 2;
inline constexpr std::size_t kSetupReceiveHighIndex = 3;
inline constexpr std::size_t kSetupTransmitLowIndex = 4;
inline constexpr std::size_t kSetupTransmitHighIndex = 5;
inline constexpr std::uint8_t kSetupIdentifierFlags = 0x10;
inline constexpr std::uint8_t kTransmitRouteClaim = 8;
inline constexpr std::size_t kEvidenceBytes = 32;
inline constexpr unsigned int kClosingCountShift = 8;
inline constexpr unsigned int kRetiredCountShift = 16;
inline constexpr std::array<std::uint8_t, kParameterFrameBytes> kDefaultParameters{
    kParameterRequest, 0x0F, 0x8A, kUnusedParameter, 0x32, kUnusedParameter};
}
#endif
