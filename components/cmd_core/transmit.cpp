#include "cmd_core/transmit.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/numbers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
std::optional<std::uint32_t> transmit_identifier(const TransmitHeader& header, bool extended) {
    if (!header.low24) {
        return std::nullopt;
    }
    return extended ? ((std::uint32_t{header.priority} & kPriorityMask) << kPriorityShift) |
                          (*header.low24 & kHeaderDataMask)
                    : *header.low24 & can::kStandardIdMask;
}

bool valid_request_text(std::string_view canonical) {
    if (canonical.size() < kRequestHexDigitsPerByte) {
        return false;
    }
    if (canonical.size() % kRequestHexDigitsPerByte != 0) {
        if (!hex_digit(canonical.back())) {
            return false;
        }
        canonical.remove_suffix(1);
    }
    return std::ranges::all_of(canonical,
                               [](char digit) noexcept { return hex_digit(digit).has_value(); });
}
std::optional<RequestView> request_view(std::string_view canonical, const TransmitHeader& header,
                                        bool extended) {
    const auto kId = transmit_identifier(header, extended);
    if (!kId || !valid_request_text(canonical)) {
        return std::nullopt;
    }
    RequestView request{
        .id = *kId, .extended = extended, .hex_data = {}, .response_count = std::nullopt};
    if (canonical.size() % kRequestHexDigitsPerByte != 0) {
        request.response_count = hex_digit(canonical.back());
        canonical.remove_suffix(1);
    }
    request.hex_data = canonical;
    return request;
}
std::optional<can::Frame> request_chunk(const RequestView& request, std::size_t offset,
                                        std::size_t maximum) {
    if (maximum == 0 || maximum > can::kMaximumDataLength || offset >= request_size(request) ||
        request.hex_data.size() % kRequestHexDigitsPerByte != 0) {
        return std::nullopt;
    }
    can::Frame frame{.id = request.id, .extended = request.extended};
    for (; offset < request_size(request) && frame.dlc < maximum; ++offset) {
        const auto kByte = hex_number(
            request.hex_data.substr(offset * kRequestHexDigitsPerByte, kRequestHexDigitsPerByte));
        if (!kByte) {
            return std::nullopt;
        }
        frame.data.at(frame.dlc++) = static_cast<std::uint8_t>(*kByte);
    }
    return can::valid_frame(frame) ? std::optional{frame} : std::nullopt;
}
std::optional<RawRequest> raw_request(std::string_view canonical, const TransmitHeader& header,
                                      bool extended) {
    const auto kView = request_view(canonical, header, extended);
    if (!kView || request_size(*kView) > can::kMaximumDataLength) {
        return std::nullopt;
    }
    const auto kFrame = request_chunk(*kView, 0);
    return kFrame ? std::optional{RawRequest{.frame = *kFrame,
                                             .response_count = kView->response_count}}
                  : std::nullopt;
}
}
