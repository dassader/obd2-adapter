#include "config_nvs/app_list.hpp"

#include "config_core/text.hpp"
#include "esp_err.h"
#include "nvs.h"
#include "nvs_handle.hpp"

#include <cstddef>
#include <span>
#include <string_view>

namespace obd2::config {
namespace {
constexpr auto* kKey = "apps_v1";

bool valid_url(std::string_view url) {
    if ((!url.starts_with("http://") && !url.starts_with("https://")) ||
        url.find_first_of(" \\") != std::string_view::npos || !printable_utf8(url)) {
        return false;
    }
    url.remove_prefix(url.find("//") + std::string_view{"//"}.size());
    const auto kHost = url.substr(0, url.find_first_of("/?#"));
    return !kHost.empty() && kHost.find('@') == std::string_view::npos;
}

// The optional icon is one lowercase base-36 digit. Old numeric IDs are unchanged.
bool valid_target(std::string_view target) {
    const auto kTab = target.find('\t');
    if (kTab == std::string_view::npos) {
        return valid_url(target);
    }
    const auto kIcon = target.substr(kTab + 1);
    constexpr std::string_view kIconIds = "0123456789abcdefghijklmnopqrstuvwxyz";
    return kIcon.size() == 1 && kIconIds.find(kIcon.front()) != std::string_view::npos &&
           valid_url(target.substr(0, kTab));
}

bool valid_apps(std::string_view text) {
    if (text.ends_with('\n')) {
        return false;
    }
    while (!text.empty()) {
        const auto kEnd = text.find('\n');
        const auto kRow = text.substr(0, kEnd);
        const auto kTab = kRow.find('\t');
        if (kTab == std::string_view::npos || kTab == 0 || !printable_utf8(kRow.substr(0, kTab)) ||
            !valid_target(kRow.substr(kTab + 1))) {
            return false;
        }
        if (kEnd == std::string_view::npos) {
            break;
        }
        text.remove_prefix(kEnd + 1);
    }
    return true;
}
}
bool load_apps(std::span<char, kMaxAppBytes + 1> apps) {
    const detail::Handle kHandle{NVS_READONLY};
    apps.front() = '\0';
    if (kHandle.error() == ESP_ERR_NVS_NOT_FOUND) {
        return true;
    }
    if (kHandle.error() != ESP_OK) {
        return false;
    }
    std::size_t size = apps.size();
    const auto kError = nvs_get_str(kHandle.get(), kKey, apps.data(), &size);
    return kError == ESP_ERR_NVS_NOT_FOUND ||
           (kError == ESP_OK && size > 0 && valid_apps({apps.data(), size - 1}));
}
bool store_apps(const AppList& apps) {
    if (apps.back() != '\0' || !valid_apps(apps.data())) {
        return false;
    }
    const detail::Handle kHandle{NVS_READWRITE};
    return kHandle.error() == ESP_OK && nvs_set_str(kHandle.get(), kKey, apps.data()) == ESP_OK &&
           nvs_commit(kHandle.get()) == ESP_OK;
}
}
