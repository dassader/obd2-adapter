#include "tp20_core/codec.hpp"

#include "can_core/bus.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::tp20 {
namespace {
constexpr std::uint8_t kSequenceMask = 0x0F;
constexpr std::uint8_t kEnd = 0x10;
constexpr std::uint8_t kNoAck = 0x20;
constexpr std::uint64_t kTotalCapUs = 300000000;

ParsedCommand argument_command(CommandKind kind, std::string_view argument, std::size_t width,
                               bool optional) {
    if (argument.empty() && optional) {
        return {.command = {.kind = kind, .payload = {}}};
    }
    const auto kValue = hexadecimal(argument);
    if (argument.size() != width || !kValue) {
        return {.error = ParseError::kArgument};
    }
    return {.command = {.kind = kind, .argument = *kValue, .payload = {}, .setter = true}};
}
}

std::optional<std::uint32_t> hexadecimal(std::string_view text) {
    constexpr std::size_t kDigits = 8;
    constexpr std::uint32_t kRadix = 16;
    if (text.empty() || text.size() > kDigits) {
        return std::nullopt;
    }
    std::uint32_t result = 0;
    for (const char kCharacter : text) {
        std::uint32_t digit = 0;
        if (kCharacter >= '0' && kCharacter <= '9') {
            digit = static_cast<std::uint32_t>(kCharacter - '0');
        } else if (kCharacter >= 'A' && kCharacter <= 'F') {
            constexpr std::uint32_t kLetterOffset = 10;
            digit = static_cast<std::uint32_t>(kCharacter - 'A') + kLetterOffset;
        } else {
            return std::nullopt;
        }
        result = (result * kRadix) + digit;
    }
    return result;
}

namespace {
ParsedCommand parse_payload(std::string_view text) {
    const auto kPayload = text.substr(3);
    if (kPayload.empty() || kPayload.size() % kPayloadByteHexDigits != 0) {
        return {.error = ParseError::kArgument};
    }
    for (std::size_t offset = 0; offset < kPayload.size(); offset += kPayloadByteHexDigits) {
        if (!hexadecimal(kPayload.substr(offset, kPayloadByteHexDigits))) {
            return {.error = ParseError::kArgument};
        }
    }
    if (kPayload.size() / kPayloadByteHexDigits > kMessageBytes) {
        return {.error = ParseError::kPayload};
    }
    return {
        .command = {.kind = text.starts_with("TPX") ? CommandKind::kExchange : CommandKind::kSend,
                    .payload = kPayload}};
}
ParsedCommand check_range(ParsedCommand parsed) {
    if (parsed.error != ParseError::kNone || !parsed.command.setter) {
        return parsed;
    }
    const auto& command = parsed.command;
    if ((command.kind == CommandKind::kOpen || command.kind == CommandKind::kSelect) &&
        command.argument == 0) {
        parsed.error = ParseError::kUnit;
    } else if ((command.kind == CommandKind::kHostTimeout && command.argument == 0) ||
               (command.kind == CommandKind::kProbePeriod && command.argument != 0 &&
                command.argument < kMinimumProbePeriodMs)) {
        parsed.error = ParseError::kParameter;
    }
    return parsed;
}
}
ParsedCommand parse_command(std::string_view text) {
    struct Exact {
        std::string_view text;
        CommandKind kind;
    };
    constexpr std::array kExact{Exact{.text = "TPI", .kind = CommandKind::kIdentity},
                                Exact{.text = "TPST", .kind = CommandKind::kStatus},
                                Exact{.text = "TPC", .kind = CommandKind::kClose},
                                Exact{.text = "TPC*", .kind = CommandKind::kCloseAll},
                                Exact{.text = "TPR", .kind = CommandKind::kReceive},
                                Exact{.text = "TPD", .kind = CommandKind::kDone},
                                Exact{.text = "TPK", .kind = CommandKind::kProbe},
                                Exact{.text = "TPZ", .kind = CommandKind::kReset}};
    for (const auto& entry : kExact) {
        if (text == entry.text) {
            return {.command = {.kind = entry.kind, .payload = {}}};
        }
    }
    if (text.starts_with("TPX") || text.starts_with("TPS")) {
        return parse_payload(text);
    }
    struct Root {
        std::string_view prefix;
        CommandKind kind;
        std::size_t width;
        bool optional;
    };
    constexpr std::array kRoots{
        Root{.prefix = "TPTO", .kind = CommandKind::kHostTimeout, .width = 4, .optional = true},
        Root{.prefix = "TPO", .kind = CommandKind::kOpen, .width = 2, .optional = false},
        Root{.prefix = "TPH", .kind = CommandKind::kSelect, .width = 2, .optional = false},
        Root{.prefix = "TPK", .kind = CommandKind::kProbePeriod, .width = 4, .optional = false},
        Root{.prefix = "TPP", .kind = CommandKind::kParameters, .width = 6, .optional = true}};
    for (const auto& root : kRoots) {
        if (text.starts_with(root.prefix)) {
            return check_range(argument_command(root.kind, text.substr(root.prefix.size()),
                                                root.width, root.optional));
        }
    }
    return {.error = ParseError::kCommand};
}

std::uint64_t compact_time_us(std::uint8_t code) {
    constexpr std::uint8_t kValueMask = 63;
    constexpr unsigned int kExponentShift = 6;
    constexpr std::array<std::uint64_t, 4> kUnits{100, 1000, 10000, 100000};
    return (code & kValueMask) * kUnits.at(code >> kExponentShift);
}
Parameters::Parameters(const can::Frame& frame) {
    std::copy_n(frame.data.begin(), bytes_.size(), bytes_.begin());
}
void Parameters::set_tuple(std::uint32_t tuple) {
    constexpr unsigned int kBlockShift = 16;
    constexpr std::uint32_t kByteMask = 255;
    bytes_.at(kParameterBlockIndex) = static_cast<std::uint8_t>(tuple >> kBlockShift);
    bytes_.at(kParameterT1Index) = static_cast<std::uint8_t>((tuple >> kByteBits) & kByteMask);
    bytes_.at(kParameterT3Index) = static_cast<std::uint8_t>(tuple & kByteMask);
}
std::uint64_t Parameters::t1_us() const {
    return compact_time_us(bytes_.at(kParameterT1Index));
}
std::uint64_t Parameters::t3_us() const {
    return compact_time_us(bytes_.at(kParameterT3Index));
}
bool Parameters::valid() const {
    constexpr std::uint64_t kMinimumT1 = 20000;
    constexpr std::uint64_t kMaximumT1 = 1000000;
    constexpr std::uint64_t kMinimumT3 = 100;
    constexpr std::uint64_t kMaximumT3 = 20000;
    constexpr std::uint64_t kCrossFactor = 4;
    const auto kUnused = [](std::uint8_t value) { return value == 0 || value == kUnusedParameter; };
    return (bytes_.front() == kParameterRequest || bytes_.front() == kParameterResponse) &&
           bytes_.at(1) >= 1 && bytes_.at(1) <= kBlockFrames &&
           kUnused(bytes_.at(kParameterUnusedT2Index)) &&
           kUnused(bytes_.at(kParameterUnusedT4Index)) && t1_us() >= kMinimumT1 &&
           t1_us() <= kMaximumT1 && t3_us() >= kMinimumT3 && t3_us() <= kMaximumT3 &&
           t1_us() > kCrossFactor * t3_us();
}
bool Parameters::same_tuple(const Parameters& other) const {
    return std::ranges::equal(std::span{bytes_}.subspan(1), std::span{other.bytes_}.subspan(1));
}
can::Frame Parameters::reply(std::uint32_t identifier) const {
    can::Frame frame{.id = identifier, .dlc = kParameterFrameBytes};
    std::ranges::copy(bytes_, frame.data.begin());
    frame.data.front() = kParameterResponse;
    frame.data.at(kParameterUnusedT2Index) = kUnusedParameter;
    frame.data.at(kParameterUnusedT4Index) = kUnusedParameter;
    return frame;
}
std::size_t frame_count(std::size_t length) {
    constexpr std::size_t kFirst = 5;
    constexpr std::size_t kFollowing = 7;
    return 1 + (length <= kFirst ? 0 : (length - kFirst + kFollowing - 1) / kFollowing);
}
std::optional<std::uint64_t> total_budget_us(std::size_t length, const Parameters& parameters) {
    if (length == 0 || length > kMessageBytes || !parameters.valid()) {
        return std::nullopt;
    }
    constexpr std::uint64_t kBase = 1000000;
    constexpr std::uint64_t kDriver = 20000;
    constexpr std::uint64_t kAttempts = 3;
    const std::uint64_t kFrames = frame_count(length);
    const auto kBlockSize = parameters.block_size();
    const auto kBlocks = (kFrames + kBlockSize - 1) / kBlockSize;
    return std::min(kTotalCapUs, kBase + (kAttempts * (kFrames * (parameters.t3_us() + kDriver) +
                                                       kBlocks * parameters.t1_us())));
}
can::Frame setup_frame(SetupRequest request) {
    constexpr std::uint16_t kByteMask = 0xFF;
    constexpr unsigned int kHighShift = 8;
    return {.id = kSetupBaseId,
            .data = {request.unit, kSetupRequest, 0, kSetupIdentifierFlags,
                     static_cast<std::uint8_t>(request.receive_id & kByteMask),
                     static_cast<std::uint8_t>(request.receive_id >> kHighShift), 1},
            .dlc = kSetupFrameBytes};
}

std::optional<SetupReply> decode_setup(const can::Frame& frame, SetupRequest request) {
    constexpr std::uint8_t kHighMask = 0xF8;
    constexpr unsigned int kHighShift = 8;
    if (frame.id != kSetupBaseId + request.unit || frame.extended || frame.remote ||
        frame.dlc != kSetupFrameBytes || frame.data.at(0) != 0 ||
        frame.data.at(1) != kSetupResponse || frame.data.at(kSetupProtocolIndex) != 1 ||
        (frame.data.at(kSetupReceiveHighIndex) & kHighMask) != 0 ||
        (frame.data.at(kSetupTransmitHighIndex) & kHighMask) != 0) {
        return std::nullopt;
    }
    const auto kReceive =
        static_cast<std::uint16_t>(frame.data.at(kSetupReceiveLowIndex) |
                                   (frame.data.at(kSetupReceiveHighIndex) << kHighShift));
    const auto kTransmit =
        static_cast<std::uint16_t>(frame.data.at(kSetupTransmitLowIndex) |
                                   (frame.data.at(kSetupTransmitHighIndex) << kHighShift));
    if (kReceive != request.receive_id || kTransmit < kDataBaseId || kTransmit == kReceive) {
        return std::nullopt;
    }
    return SetupReply{.transmit_id = kTransmit, .receive_id = kReceive};
}

std::optional<EncodedData> encode_data(std::uint16_t identifier,
                                       std::span<const std::uint8_t> payload,
                                       DataPosition position) {
    if (identifier > can::kStandardIdMask || payload.empty() || payload.size() > kMessageBytes ||
        position.offset >= payload.size()) {
        return std::nullopt;
    }
    const std::size_t kHeaderSize = position.offset == 0 ? 3 : 1;
    const auto kCount =
        std::min(payload.size() - position.offset, can::kMaximumDataLength - kHeaderSize);
    const bool kEndOfMessage = position.offset + kCount == payload.size();
    can::Frame frame{.id = identifier, .dlc = static_cast<std::uint8_t>(kHeaderSize + kCount)};
    frame.data.front() =
        static_cast<std::uint8_t>((position.sequence & kSequenceMask) | (kEndOfMessage ? kEnd : 0) |
                                  (position.block_boundary || kEndOfMessage ? 0 : kNoAck));
    if (position.offset == 0) {
        constexpr unsigned int kHighShift = 8;
        constexpr std::size_t kByteMask = 0xFF;
        frame.data.at(1) = static_cast<std::uint8_t>(payload.size() >> kHighShift);
        frame.data.at(kPayloadLengthLowIndex) =
            static_cast<std::uint8_t>(payload.size() & kByteMask);
    }
    std::ranges::copy(payload.subspan(position.offset, kCount),
                      std::span{frame.data}.subspan(kHeaderSize).begin());
    return EncodedData{.frame = frame,
                       .consumed = kCount,
                       .end = kEndOfMessage,
                       .requests_ack = position.block_boundary || kEndOfMessage};
}
}
