#ifndef OBD2_HOST_LINK_APP_ROUTES_HPP
#define OBD2_HOST_LINK_APP_ROUTES_HPP

#include "config_nvs/app_list.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>

namespace obd2::link::detail {
inline constexpr std::string_view kAppPrefix = "/apps/";
inline constexpr std::size_t kIdLength = 16;
using AppId = std::array<char, kIdLength>;

// FNV-1a over the saved URL bytes. Bookmarks survive renames and list reordering.
inline AppId app_id(std::string_view url) {
    constexpr std::uint64_t kOffset = 14695981039346656037ULL;
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    auto hash = kOffset;
    for (const char kByte : url) {
        hash = (hash ^ static_cast<unsigned char>(kByte)) * kPrime;
    }
    constexpr std::string_view kHex = "0123456789abcdef";
    AppId id{};
    for (char& digit : std::views::reverse(id)) {
        digit = kHex.at(hash % kHex.size());
        hash /= kHex.size();
    }
    return id;
}

inline std::string_view next_row(std::string_view& list) {
    const auto kLine = list.substr(0, list.find('\n'));
    list.remove_prefix(kLine.size());
    if (!list.empty()) {
        list.remove_prefix(1);
    }
    return kLine;
}

inline AppId row_id(std::string_view row) {
    const auto kFields = row.substr(row.find('\t') + 1);
    return app_id(kFields.substr(0, kFields.find('\t')));
}

inline std::optional<std::size_t> select_row(std::string_view list, std::span<char> out,
                                             std::string_view id) {
    std::string_view selected;
    while (!list.empty()) {
        const auto kRow = next_row(list);
        const auto kId = row_id(kRow);
        if (id != std::string_view{kId.data(), kId.size()}) {
            continue;
        }
        if (!selected.empty()) {
            return std::nullopt; // Never resolve an ambiguous bookmark to the wrong app.
        }
        selected = kRow;
    }
    if (selected.empty()) {
        return std::nullopt;
    }
    std::memmove(out.data(), selected.data(), selected.size());
    return selected.size();
}

}
#endif
