#include "config_core/text.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace obd2::config {
namespace {
// Allowed lead and second bytes for one UTF-8 scalar. Excludes control
// characters, overlong encodings, surrogates and values above U+10FFFF.
struct Sequence {
    std::uint8_t first;
    std::uint8_t last;
    std::uint8_t second_min;
    std::uint8_t second_max;
    std::size_t width;
};
constexpr std::array kSequences{
    Sequence{.first = 0xC2, .last = 0xC2, .second_min = 0xA0, .second_max = 0xBF, .width = 2},
    Sequence{.first = 0xC3, .last = 0xDF, .second_min = 0x80, .second_max = 0xBF, .width = 2},
    Sequence{.first = 0xE0, .last = 0xE0, .second_min = 0xA0, .second_max = 0xBF, .width = 3},
    Sequence{.first = 0xE1, .last = 0xEC, .second_min = 0x80, .second_max = 0xBF, .width = 3},
    Sequence{.first = 0xED, .last = 0xED, .second_min = 0x80, .second_max = 0x9F, .width = 3},
    Sequence{.first = 0xEE, .last = 0xEF, .second_min = 0x80, .second_max = 0xBF, .width = 3},
    Sequence{.first = 0xF0, .last = 0xF0, .second_min = 0x90, .second_max = 0xBF, .width = 4},
    Sequence{.first = 0xF1, .last = 0xF3, .second_min = 0x80, .second_max = 0xBF, .width = 4},
    Sequence{.first = 0xF4, .last = 0xF4, .second_min = 0x80, .second_max = 0x8F, .width = 4}};
bool next_character(std::string_view& text) noexcept {
    const auto kLead = static_cast<std::uint8_t>(text.front());
    if (kLead >= ' ' && kLead <= '~') {
        text.remove_prefix(1);
        return true;
    }
    const auto* const kSeq = std::ranges::find_if(kSequences, [kLead](const Sequence& seq) {
        return kLead >= seq.first && kLead <= seq.last;
    });
    if (kSeq == kSequences.end() || text.size() < kSeq->width) {
        return false;
    }
    const auto kSecond = static_cast<std::uint8_t>(text.at(1));
    if (kSecond < kSeq->second_min || kSecond > kSeq->second_max) {
        return false;
    }
    constexpr std::size_t kPrefix = 2;
    const auto kTail = text.substr(kPrefix, kSeq->width - kPrefix);
    text.remove_prefix(kSeq->width);
    return std::ranges::all_of(kTail, [](char byte) {
        constexpr auto kFirst = 0x80;
        constexpr auto kLast = 0xBF;
        const auto kValue = static_cast<std::uint8_t>(byte);
        return kValue >= kFirst && kValue <= kLast;
    });
}
}
bool printable_utf8(std::string_view bytes) noexcept {
    while (!bytes.empty()) {
        if (!next_character(bytes)) {
            return false;
        }
    }
    return true;
}
}
