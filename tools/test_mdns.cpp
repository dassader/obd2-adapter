#include "discovery.hpp"
#include "host_link/wireless.hpp"
#include "nvs.h"
#include "wifi_scan_command.hpp"
#include "wireless_commands.hpp"

#include <cassert>
#include <string>

namespace obd2::link {
Mode mode() {
    return Mode::kStation;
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
int main() {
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
}
