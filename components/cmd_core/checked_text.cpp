#include "cmd_core/checked_text.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
namespace obd2::cmd {
void CheckedText::Deleter::operator()(char* bytes) const {

    std::free(bytes);
}
std::span<char> CheckedText::storage() {
    return heap_ ? std::span{heap_.get(), capacity_} : std::span{inline_};
}
std::string_view CheckedText::view() const {
    return {heap_ ? heap_.get() : inline_.data(), size_};
}
bool CheckedText::reserve(std::size_t required) {
    if (required <= capacity_) {
        return true;
    }
    constexpr auto kMaximum = std::numeric_limits<std::size_t>::max();
    constexpr std::size_t kLinearThreshold = 4096;
    constexpr std::size_t kLinearStep = 256;

    const auto kGrowth = capacity_ >= kLinearThreshold ? kLinearStep : capacity_;
    const auto kNext = capacity_ + std::min(kGrowth, kMaximum - capacity_);
    const auto kCapacity = std::max(required, kNext);
    OwnedBytes bytes{static_cast<char*>(allocate_(kCapacity))};
    if (!bytes) {
        return false;
    }
    if (size_ != 0) {
        std::memcpy(bytes.get(), view().data(), size_);
    }
    heap_ = std::move(bytes);
    capacity_ = kCapacity;
    return true;
}
bool CheckedText::append(char byte) {
    if (size_ == std::numeric_limits<std::size_t>::max() || !reserve(size_ + 1)) {
        return false;
    }
    storage()[size_++] = byte;
    return true;
}
bool CheckedText::assign(std::string_view text) {
    if (text.size() <= inline_.size()) {
        if (!text.empty()) {
            std::memmove(inline_.data(), text.data(), text.size());
        }
        heap_.reset();
        capacity_ = inline_.size();
    } else {
        if (!reserve(text.size())) {
            return false;
        }
        std::memmove(storage().data(), text.data(), text.size());
    }
    size_ = text.size();
    return true;
}
void CheckedText::compact_ascii_uppercase() {
    auto bytes = storage();
    std::size_t written = 0;
    for (std::size_t index = 0; index < size_; ++index) {
        char byte = bytes[index];
        if (byte == ' ' || byte == '\t') {
            continue;
        }
        if (byte >= 'a' && byte <= 'z') {
            byte = static_cast<char>(byte - 'a' + 'A');
        }
        bytes[written++] = byte;
    }
    size_ = written;
}
void CheckedText::pop_back() {
    if (size_ != 0) {
        --size_;
    }
}
void CheckedText::release() {
    heap_.reset();
    capacity_ = inline_.size();
    size_ = 0;
}
}
