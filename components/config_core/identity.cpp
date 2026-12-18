#include "config_core/identity_store.hpp"
#include "config_core/read_state.hpp"
#include "config_core/text.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
namespace obd2::config {
std::string_view identity_view(const IdentityText& text) noexcept {
    return {text.bytes.data(), text.length};
}

bool identity_equal(const IdentityText& left, const IdentityText& right) noexcept {
    return left.length == right.length && left.length <= kIdentityTextCapacity &&
           std::ranges::equal(identity_view(left), identity_view(right));
}

bool valid_identity_text(const IdentityText& text, std::size_t maximum) noexcept {
    if (text.length > kIdentityTextCapacity || text.length > maximum) {
        return false;
    }
    return printable_utf8(identity_view(text));
}

std::optional<std::string_view> identity_response(const IdentityTextRead& read,
                                                  IdentitySlot slot) noexcept {
    if (read.state == ReadState::kUnavailable) {
        return std::nullopt;
    }
    return read.state == ReadState::kPresent ? identity_view(read.value) : identity_default(slot);
}

std::optional<IdentityText> identity_text(std::string_view text, std::size_t maximum) {
    while (!text.empty() && text.front() == ' ') {
        text.remove_prefix(1);
    }
    while (!text.empty() && text.back() == ' ') {
        text.remove_suffix(1);
    }
    if (text.size() > maximum || text.size() > kIdentityTextCapacity) {
        return std::nullopt;
    }
    IdentityText result;
    result.length = text.size();
    std::ranges::copy(text, result.bytes.begin());
    return valid_identity_text(result, maximum) ? std::optional{result} : std::nullopt;
}
}
