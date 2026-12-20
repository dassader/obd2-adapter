#include "discovery.hpp"
#include "host_link/remote.hpp"
#include "host_link/wireless.hpp"
#include "nvs.h"
#include "remote.hpp"
#include "wifi_scan_command.hpp"
#include "wireless_commands.hpp"

#include <cassert>
#include <string>

namespace obd2::link {
std::uint32_t uptime = 95;
std::uint32_t detail::remote_seconds() {
    return uptime;
}
Mode current_mode = Mode::kStation;
std::uint32_t wifi_ipv4() {
    return 1;
}
Mode mode() {
    return current_mode;
}
bool configure_ap(const Credentials&) {
    return false;
}
bool prepare(Mode) {
    return false;
}
bool prepare_station(const Credentials&) {
    return false;
}
bool valid_credentials(const Credentials&) {
    return false;
}
bool load_credentials(bool, Credentials&) {
    return false;
}
}
namespace obd2 {
std::string escaped_ssid(std::string_view text) {
    return std::string{text};
}
cmd::Execution wifi_scan_command(cmd::Replies&) {
    std::abort();
}
}
namespace {
using namespace obd2;
class Capture final : public cmd::Output {
  public:
    bool write(std::span<const char> bytes) override {
        text.append(bytes.data(), bytes.size());
        return true;
    }
    std::string text;
};
std::string query(std::string_view input) {
    cmd::State state{};
    state.linefeeds = false;
    Capture out;
    cmd::Replies replies{out, state};
    auto result = wireless_command(cmd::Command{input}, replies);
    assert(result && result->delivered);
    return out.text;
}
}
int main(int argc, char** argv) {
    using namespace link::detail;
    const std::string url = "ws://192.168.0.2:35001/Adapter?x=1";
    const std::string off = "+REMOTE:OFF\rOK\r";
    if (argc == 2) {
        const bool restored = std::string_view{argv[1]} == "restored";
        fake_nvs::saved = restored ? url : "http://bad";
        assert(query("AT+REMOTE?") ==
               (restored ? "+REMOTE:WAITING," + url + "\r+REMOTESTATS:0,0,0,0\rOK\r" : off));
        return 0;
    }
    const std::string factory = "+MDNS:012345abcdef.local\rOK\r";
    const std::string ap = "+CWSAP:\"OBD2-abcdef\",\"\",1,0\rOK\r";
    assert(query("AT+MDNS?") == factory);
    assert(query("AT+MDNS=\"Garage-1\"") == "OK\r");
    assert(link::take_hostname_change() && !link::take_hostname_change());
    assert(query("AT+MDNS?") == "+MDNS:garage-1.local\rOK\r");
    assert(query("AT+MDNSDEFAULT?") == factory);
    assert(query("AT+CWSAP?") == ap && query("AT+CWSAPDEFAULT?") == ap);
    for (auto invalid : {"=x", "=", "=\"a\"b", "=\"a b\"", "=\"-x\"", "=\"x-\"", "=\"a.b\"",
                         "=\"a_b\"", "=\"ä\""}) {
        assert(query("AT+MDNS" + std::string{invalid}) == "ERROR\r");
    }
    const std::string longest(63, 'z');
    assert(query("AT+MDNS=\"" + longest + "z\"") == "ERROR\r");
    assert(fake_nvs::writes == 1 && !link::take_hostname_change());
    fake_nvs::fail_commit = true;
    assert(query("AT+MDNS=\"x\"") == "ERROR\r");
    assert(!link::take_hostname_change());
    assert(query("AT+MDNS?") == "+MDNS:garage-1.local\rOK\r");
    fake_nvs::fail_commit = false;
    assert(query("AT+MDNS=\"" + longest + "\"") == "OK\r");
    assert(query("AT+MDNS?") == "+MDNS:" + longest + ".local\rOK\r");
    assert(query("AT+MDNS=\"a\"") == "OK\r");
    assert(query("AT+CWSAP?") == ap);
    assert(query("AT+MDNS=\"\"") == "OK\r");
    assert(query("AT+MDNS?") == factory);
    fake_nvs::saved = "bad name";
    assert(query("AT+MDNS?") == factory);
    assert(query("AT+REMOTE?") == off);
    for (auto value : {"", "ws://", "wss://:90", "ws://bad..name", "ws://-host", "ws://host:",
                       "ws://host:65536", "ws://host:0", "ws://host:1x", "http://host", "ws://a b",
                       "ws://a/b c", "ws://a/b#c", "ws://a/b\r\nx", "ws://user@host"}) {
        assert(query("AT+REMOTE=" + std::string{value}) == "ERROR\r");
    }
    assert(query("AT+REMOTE=ws://x/" + std::string(249, 'a')) == "ERROR\r");
    assert(query("AT+REMOTE=" + url) == "OK\r");
    const auto first = remote_target();
    assert(!first.secure && first.port == 35001 && std::string{first.host.data()} == "192.168.0.2");
    assert(url.substr(first.path) == "/Adapter?x=1");
    remote_connected(first.revision);
    link::uptime += 65;
    remote_traffic(first.revision, {.received = 4, .sent = 12});
    assert(remote_active() &&
           query("AT+REMOTE?") == "+REMOTE:CONNECTED," + url + "\r+REMOTESTATS:65,4,12,0\rOK\r");
    remote_connected(0);
    assert(link::remote_stats() == "0,4,12,0");
    remote_connected(first.revision);
    link::uptime += 2;
    remote_traffic(first.revision, {.received = 3, .sent = 42});
    assert(link::remote_stats() == "2,7,54,1");
    fake_nvs::fail_commit = true;
    assert(query("AT+REMOTE=0") == "ERROR\r" && remote_active());
    fake_nvs::fail_commit = false;
    pause_remote();
    assert(!remote_active() &&
           query("AT+REMOTE?") == "+REMOTE:PAUSED," + url + "\r+REMOTESTATS:0,7,54,1\rOK\r");
    assert(query("AT+REMOTE=wss://cloud.example") == "OK\r");
    assert(remote_target().secure && remote_target().port == 443);
    assert(remote_revision() != first.revision && !remote_active());
    remote_connected(first.revision);
    remote_traffic(first.revision, {.received = 400, .sent = 10});
    assert(link::remote_stats() == "0,0,0,0");
    link::current_mode = link::Mode::kAccessPoint;
    assert(query("AT+REMOTE?") == "+REMOTE:WIFI,wss://cloud.example\r+REMOTESTATS:0,0,0,0\rOK\r");
    assert(query("AT+REMOTE=ws://lab") == "OK\r" && remote_target().port == 80);
    assert(query("AT+REMOTE=0") == "OK\r" && remote_revision() == 0);
    assert(query("AT+REMOTE?") == off && fake_nvs::saved == "0");
}
