#include "cmd_core/filter.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/numbers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace obd2::cmd {
namespace {
constexpr std::size_t kDigitsPerByte = 2;
constexpr std::size_t kStandardHeaderBytes = 2;
constexpr std::size_t kExtendedHeaderBytes = 4;
constexpr unsigned int kByteBits = 8;
constexpr unsigned int kNibbleBits = 4;
std::optional<std::uint8_t> prefix_byte(std::string_view text, std::size_t offset) {
    if (offset == 0 && text.size() % kDigitsPerByte != 0) {
        return hex_digit(text.front());
    }
    const auto kPosition = (offset * kDigitsPerByte) - (text.size() % kDigitsPerByte);
    const auto kHigh = hex_digit(text.at(kPosition));
    const auto kLow = hex_digit(text.at(kPosition + 1));
    if (!kHigh || !kLow) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>((*kHigh << kNibbleBits) | *kLow);
}
bool prefixes_overlap(const MessageFilter& left, const MessageFilter& right) {
    if (left.size > kMaximumFilterBytes || right.size > kMaximumFilterBytes) {
        return false;
    }
    const auto kCommon = std::min(left.size, right.size);
    for (std::size_t index = 0; index < kCommon; ++index) {
        if (((left.pattern.at(index) ^ right.pattern.at(index)) & left.mask.at(index) &
             right.mask.at(index)) != 0) {
            return false;
        }
    }
    return true;
}
}
std::optional<MessageFilter> message_filter(std::string_view arguments) {
    const auto kComma = arguments.find(',');
    if (kComma == std::string_view::npos) {
        return std::nullopt;
    }
    const auto kPattern = arguments.substr(0, kComma);
    const auto kMask = arguments.substr(kComma + 1);
    const auto kSize = (kPattern.size() + 1) / kDigitsPerByte;
    if (kPattern.size() != kMask.size() || kSize > kMaximumFilterBytes) {
        return std::nullopt;
    }
    MessageFilter filter{.size = kSize};
    for (std::size_t index = 0; index < kSize; ++index) {
        const auto kPatternByte = prefix_byte(kPattern, index);
        const auto kMaskByte = prefix_byte(kMask, index);
        if (!kPatternByte || !kMaskByte) {
            return std::nullopt;
        }
        filter.pattern.at(index) = *kPatternByte;
        filter.mask.at(index) = *kMaskByte;
    }
    return filter;
}

bool matches_filter(const MessageFilter& filter, const can::Frame& frame) {
    const auto kHeaderBytes = frame.extended ? kExtendedHeaderBytes : kStandardHeaderBytes;
    const std::size_t kDataBytes = frame.remote ? 0 : frame.dlc;
    if (!can::valid_frame(frame) || filter.size > kMaximumFilterBytes ||
        filter.size > kHeaderBytes + kDataBytes) {
        return false;
    }
    for (std::size_t index = 0; index < filter.size; ++index) {
        const auto kByte =
            index < kHeaderBytes
                ? static_cast<std::uint8_t>(frame.id >> ((kHeaderBytes - index - 1) * kByteBits))
                : frame.data.at(index - kHeaderBytes);
        if (((kByte ^ filter.pattern.at(index)) & filter.mask.at(index)) != 0) {
            return false;
        }
    }
    return true;
}
FilterList& FilterList::operator=(FilterList&& other) noexcept {
    if (this != &other) {
        clear();
        head_ = std::move(other.head_);
        allocate_ = other.allocate_;
    }
    return *this;
}
FilterList::~FilterList() {
    clear();
}
void FilterList::Deleter::operator()(Node* node) const {
    std::destroy_at(node);

    std::free(node);
}
bool FilterList::add(const MessageFilter& filter) {

    void* storage = allocate_(sizeof(Node));
    if (storage == nullptr) {
        return false;
    }
    OwnedNode node{
        std::construct_at(static_cast<Node*>(storage), Node{.filter = filter, .next = nullptr})};
    node->next = std::move(head_);
    head_ = std::move(node);
    return true;
}
bool FilterList::matches(const can::Frame& frame) const {
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (matches_filter(node->filter, frame)) {
            return true;
        }
    }
    return false;
}
bool FilterList::overlaps(const MessageFilter& known) const {
    for (const Node* node = head_.get(); node != nullptr; node = node->next.get()) {
        if (prefixes_overlap(node->filter, known)) {
            return true;
        }
    }
    return false;
}
void FilterList::clear() {
    while (head_) {
        auto next = std::move(head_->next);
        head_ = std::move(next);
    }
}
}
