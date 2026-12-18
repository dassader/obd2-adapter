#include "periodic_commands.hpp"

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "segmented_iso.hpp"
#include "segmented_j1939.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>

namespace obd2::cmd {
namespace {
constexpr std::string_view kAddPrefix = "STPPMA";
constexpr std::string_view kClearCommand = "STPPMC";
constexpr std::string_view kDeletePrefix = "STPPMD";
constexpr std::size_t kMaximumHandleDigits = sizeof(PeriodicHandle) * 2;
constexpr int kHexadecimalBase = 16;

struct AddArguments {
    std::string_view period;
    std::string_view header;
    std::string_view data;
};

Execution answer(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}

std::optional<AddArguments> add_arguments(std::string_view text) {
    const auto kFirst = text.find(',');
    if (kFirst == std::string_view::npos) {
        return std::nullopt;
    }
    const auto kSecond = text.find(',', kFirst + 1);
    if (kSecond == std::string_view::npos ||
        text.find(',', kSecond + 1) != std::string_view::npos) {
        return std::nullopt;
    }
    const auto kPeriod = text.substr(0, kFirst);
    const auto kHeader = text.substr(kFirst + 1, kSecond - kFirst - 1);
    if (kPeriod.empty() || kHeader.empty()) {
        return std::nullopt;
    }
    return AddArguments{.period = kPeriod, .header = kHeader, .data = text.substr(kSecond + 1)};
}

std::optional<std::uint64_t> period_number(std::string_view text) {

    std::uint64_t value = 0;
    const auto* const kBegin = std::to_address(text.begin());
    const auto* const kEnd = std::to_address(text.end());
    const auto kConverted = std::from_chars(kBegin, kEnd, value);
    if (kConverted.ec != std::errc{} || kConverted.ptr != kEnd) {
        return std::nullopt;
    }
    return value;
}

std::string_view hexadecimal_handle(PeriodicHandle handle,
                                    std::array<char, kMaximumHandleDigits + 1>& buffer) {
    const auto kConverted =
        std::to_chars(buffer.data(), std::to_address(buffer.end()), handle, kHexadecimalBase);
    if (kConverted.ec != std::errc{}) {
        return {};
    }
    const auto kLength = static_cast<std::size_t>(std::distance(buffer.data(), kConverted.ptr));
    for (std::size_t index = 0; index < kLength; ++index) {
        char& digit = buffer.at(index);
        if (digit >= 'a' && digit <= 'f') {
            digit = static_cast<char>(digit - 'a' + 'A');
        }
    }
    return {buffer.data(), kLength};
}

std::optional<PeriodicTransfer> transfer_definition(const RequestView& request, const State& state,
                                                    const CanAddressing& addressing) {
    if (!state.protocol || !state.transmit_segmentation) {
        return std::nullopt;
    }
    if (j1939_protocol_selected(state)) {
        const auto kOptions = segmented_j1939_options(request);
        return kOptions ? std::optional{PeriodicTransfer{
                              .payload = {}, .iso = std::nullopt, .j1939 = kOptions}}
                        : std::nullopt;
    }
    const bool kIso = state.protocol->preset.transport == CanTransport::kIsoTp;
    const auto kOptions = kIso ? segmented_iso_options(request, state) : std::nullopt;
    if (kIso && !kOptions) {
        return std::nullopt;
    }
    constexpr std::uint32_t kDefaultRawSeparationUs = 1000;
    return PeriodicTransfer{.payload = {},
                            .addressing = addressing,
                            .iso = kOptions,
                            .separation_us =
                                state.separation_time_us.value_or(kDefaultRawSeparationUs)};
}
std::optional<PeriodicDefinition> with_payload(PeriodicDefinition saved,
                                               const RequestView& kRequest, const State& state,
                                               const CanAddressing& kAddressing) {
    if (!saved.input) {
        return std::nullopt;
    }
    const bool kPci = saved.input->generate_pci;
    const auto kOriginalId = saved.input->frame.id;
    const auto kCapacity = can::kMaximumDataLength - static_cast<std::size_t>(kPci) -
                           static_cast<std::size_t>(uses_address_extension(kAddressing));
    if (request_size(kRequest) > kCapacity) {
        saved.transfer = transfer_definition(kRequest, state, kAddressing);
        return saved.transfer ? std::optional{saved} : std::nullopt;
    }
    const auto kRaw = request_chunk(kRequest, 0);
    const auto kFrame = kRaw
                            ? addressed_request(*kRaw, kAddressing, kPci, saved.format.variable_dlc)
                            : std::nullopt;
    if (!kFrame) {
        return std::nullopt;
    }
    saved.frame = *kFrame;
    saved.input->frame = *kRaw;
    saved.input->frame.id = kOriginalId;
    return saved;
}
std::optional<PeriodicDefinition> definition(const AddArguments& arguments, const State& state,
                                             std::uint64_t period) {
    if (!state.protocol || arguments.data.size() % kRequestHexDigitsPerByte != 0 ||
        !valid_request_text(arguments.data)) {
        return std::nullopt;
    }
    const auto kHeader =
        periodic_frame({.header = arguments.header, .data = {}}, state.protocol->preset.extended);
    if (!kHeader) {
        return std::nullopt;
    }
    const bool kJ1939 = j1939_protocol_selected(state);
    const auto kAddressing = kJ1939 ? CanAddressing{} : state.addressing;
    const bool kIso = !kJ1939 && state.protocol->preset.transport == CanTransport::kIsoTp;
    const bool kPci = kIso && (state.can_auto_format || state.transmit_segmentation);
    auto header = *kHeader;
    if (kPci && header.extended && kAddressing.format == AddressFormat::kMixed) {
        header.id = mixed_transmit_identifier(header.id);
    }
    const RequestView kRequest{.id = header.id,
                               .extended = header.extended,
                               .hex_data = arguments.data,
                               .response_count = std::nullopt};
    const PeriodicDefinition kSaved{
        .period_ms = period,
        .frame = header,
        .format = state.protocol->preset,
        .input =
            PeriodicInput{.frame = *kHeader, .generate_pci = kPci, .target = kAddressing.target}};
    return with_payload(kSaved, kRequest, state, kAddressing);
}

std::optional<Execution> add_periodic(std::string_view arguments, State& state,
                                      PeriodicCommandContext context, Replies& replies) {
    const auto kArguments = add_arguments(arguments);
    const auto kPeriod = kArguments ? period_number(kArguments->period) : std::nullopt;

    if (!kArguments || !kPeriod || *kPeriod == 0 || !state.protocol || context.clock == nullptr ||
        context.policy == nullptr) {
        return answer(replies, ReplyKind::kError, "?");
    }
    const auto kDefinition = definition(*kArguments, state, *kPeriod);
    if (!kDefinition) {
        return answer(replies, ReplyKind::kError, "?");
    }
    const auto kRegisteredAtUs = context.clock->now_us();
    const auto kAdded =
        kDefinition->transfer
            ? state.periodic.add_segmented_at(*kDefinition, kArguments->data, kRegisteredAtUs,
                                              context.policy->start)
            : state.periodic.add_at(*kDefinition, kRegisteredAtUs, context.policy->start);
    if (kAdded.result == PeriodicInsert::kOutOfMemory) {
        return answer(replies, ReplyKind::kError, "OUT OF MEMORY");
    }
    if (kAdded.result != PeriodicInsert::kAdded) {
        return answer(replies, ReplyKind::kError, "?");
    }
    std::array<char, kMaximumHandleDigits + 1> buffer{};
    const auto kText = hexadecimal_handle(kAdded.handle, buffer);
    if (kText.empty()) {
        return answer(replies, ReplyKind::kError, "?");
    }
    return Execution{.kind = ReplyKind::kData, .delivered = replies.write(ReplyKind::kData, kText)};
}
}

std::optional<Execution> apply_periodic(std::string_view command, State& state,
                                        PeriodicCommandContext context, Replies& replies) {
    if (command == kClearCommand) {
        state.periodic.clear();
        return answer(replies, ReplyKind::kOk, "OK");
    }
    if (command.starts_with(kDeletePrefix)) {
        const auto kHandle = hex_number(command.substr(kDeletePrefix.size()));
        if (!kHandle || !state.periodic.erase(*kHandle)) {
            return answer(replies, ReplyKind::kError, "?");
        }
        return answer(replies, ReplyKind::kOk, "OK");
    }
    if (!command.starts_with(kAddPrefix)) {
        return std::nullopt;
    }
    return add_periodic(command.substr(kAddPrefix.size()), state, context, replies);
}
}
