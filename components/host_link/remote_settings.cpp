#include "esp_err.h"
#include "host_link/remote.hpp"
#include "host_link/wireless.hpp"
#include "nvs.h"
#include "remote.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>

namespace obd2::link {
namespace {
constexpr auto* kNamespace = "link_remote";
constexpr auto* kKey = "url";
using Record = std::array<char, detail::kUrlBytes>;

bool valid_label(std::string_view label) {
    constexpr std::size_t kLimit = 63;
    return !label.empty() && label.size() <= kLimit && label.front() != '-' &&
           label.back() != '-' && std::ranges::all_of(label, [](char byte) {
               return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                      (byte >= '0' && byte <= '9') || byte == '-';
           });
}
bool valid_host(std::string_view host) {
    if (host.size() >= detail::kHostBytes) {
        return false;
    }
    auto dot = host.find('.');
    while (dot != std::string_view::npos) {
        if (!valid_label(host.substr(0, dot))) {
            return false;
        }
        host.remove_prefix(dot + 1);
        dot = host.find('.');
    }
    return valid_label(host);
}
bool parse_authority(std::string_view address, detail::RemoteTarget& target) {
    const auto kColon = address.find(':');
    const auto kHost = address.substr(0, kColon);
    if (!valid_host(kHost)) {
        return false;
    }
    std::ranges::copy(kHost, target.host.begin());
    if (kColon == std::string_view::npos) {
        constexpr std::uint16_t kTlsPort = 443;
        target.port = target.secure ? kTlsPort : kWebPort;
        return true;
    }
    const auto kDigits = address.substr(kColon + 1);
    constexpr std::size_t kPortDigits = 5;
    const auto* const kEnd = std::to_address(kDigits.end());
    const auto kResult = std::from_chars(std::to_address(kDigits.begin()), kEnd, target.port);
    return kDigits.size() <= kPortDigits && kResult.ec == std::errc{} && kResult.ptr == kEnd &&
           target.port != 0;
}
bool parse(std::string_view url, detail::RemoteTarget& target) {
    constexpr std::string_view kWs = "ws://";
    constexpr std::string_view kWss = "wss://";
    target.secure = url.starts_with(kWss);
    if ((!target.secure && !url.starts_with(kWs)) || url.size() >= target.url.size()) {
        return false;
    }
    const auto kStart = target.secure ? kWss.size() : kWs.size();
    const auto kPath = url.find('/', kStart);
    target.path = kPath == std::string_view::npos ? url.size() : kPath;
    const auto kSuffix = url.substr(target.path);
    if (!std::ranges::all_of(kSuffix, [](char byte) {
            return byte > ' ' && byte <= '~' &&
                   std::string_view{R"(#<>"\|)"}.find(byte) == std::string_view::npos;
        })) {
        return false;
    }
    std::ranges::copy(url, target.url.begin());
    return parse_authority(url.substr(kStart, target.path - kStart), target);
}
detail::RemoteTarget load() {
    nvs_handle_t handle{};
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return {};
    }
    Record value{};
    auto size = value.size();
    const auto kResult = nvs_get_str(handle, kKey, value.data(), &size);
    nvs_close(handle);
    detail::RemoteTarget target{};
    if (kResult == ESP_OK && size > 1 && parse({value.data(), size - 1}, target)) {
        target.revision = 1;
        return target;
    }
    return {};
}
struct Traffic {
    std::uint32_t started{};
    std::uint32_t connections{};
    std::uint64_t received{};
    std::uint64_t sent{};
};
struct Settings {
    Traffic traffic{};
    std::mutex lock;
    detail::RemoteTarget target{load()};
    std::atomic<std::uint32_t> enabled{target.revision};
};
// The LED task polls this before Wi-Fi starts. Keep the first NVS read off its stack.
std::atomic<std::uint32_t>& connected_revision() {
    static std::atomic<std::uint32_t> revision{0};
    return revision;
}
Settings& settings() {
    static Settings value;
    return value;
}
bool save(std::string_view input) {
    Record value{};
    if (input.size() >= value.size()) {
        return false;
    }
    std::ranges::copy(input, value.begin());
    nvs_handle_t handle{};
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    const bool kSaved =
        nvs_set_str(handle, kKey, value.data()) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return kSaved;
}
}
bool configure_remote(std::string_view value) {
    detail::RemoteTarget next{};
    if (value != "0" && !parse(value, next)) {
        return false;
    }
    auto& state = settings();
    const std::scoped_lock kLock{state.lock};
    if (!save(value)) {
        return false;
    }
    next.revision = state.target.revision + 1;
    state.target = next;
    state.traffic = {};
    state.enabled = next.port == 0 ? 0 : next.revision;
    return true;
}
detail::RemoteTarget detail::remote_target() {
    auto& state = settings();
    const std::scoped_lock kLock{state.lock};
    return state.target;
}
std::uint32_t detail::remote_revision() {
    return settings().enabled.load();
}
void detail::remote_connected(std::uint32_t revision) {
    auto& state = settings();
    const std::scoped_lock kLock{state.lock};
    if (revision != 0) {
        if (revision != state.enabled.load()) {
            return;
        }
        ++state.traffic.connections;
        state.traffic.started = remote_seconds();
    }
    connected_revision() = revision;
}
void detail::remote_traffic(std::uint32_t revision, RemoteBytes bytes) {
    auto& state = settings();
    const std::scoped_lock kLock{state.lock};
    if (revision == state.enabled.load() && revision == connected_revision().load()) {
        state.traffic.received += bytes.received;
        state.traffic.sent += bytes.sent;
    }
}
std::string remote_stats() {
    auto& state = settings();
    const std::scoped_lock kLock{state.lock};
    const auto& traffic = state.traffic;
    const auto kSeconds = detail::remote_active() ? detail::remote_seconds() - traffic.started : 0U;
    const auto kReconnects = traffic.connections > 0 ? traffic.connections - 1 : 0U;
    return std::to_string(kSeconds) + "," + std::to_string(traffic.received) + "," +
           std::to_string(traffic.sent) + "," + std::to_string(kReconnects);
}
bool detail::remote_active() {
    const auto kRevision = connected_revision().load();
    return kRevision != 0 && remote_revision() == kRevision;
}
void detail::pause_remote() {
    settings().enabled = 0;
}
std::string remote_status() {
    const auto kTarget = detail::remote_target();
    if (kTarget.port == 0) {
        return "OFF";
    }
    const char* status = "WAITING";
    if (detail::remote_revision() == 0) {
        status = "PAUSED";
    } else if (mode() != Mode::kStation || wifi_ipv4() == 0) {
        status = "WIFI";
    } else if (connected_revision().load() == kTarget.revision) {
        status = "CONNECTED";
    }
    return std::string{status} + "," + kTarget.url.data();
}
}
