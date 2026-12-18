#include "app_settings.hpp"
#include "cmd_core/command.hpp"
#include "config_nvs/app_list.hpp"
#include "nvs.h"

#include <cassert>
#include <string>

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
    const cmd::Command command{input};
    assert(app_settings(command.canonical(), replies).delivered);
    return out.text;
}
std::string hex(std::string_view value) {
    std::string result;
    constexpr std::string_view digits = "0123456789ABCDEF";
    for (const unsigned char byte : value) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}
}
int main() {
    config::AppList loaded{};
    assert(query("AT+APPS?") == "+APPS:\r");
    const std::string list = "Сканер 1\thttps://example.com/Case?a=1,b=2#Main\n"
                             "Dashboard\thttp://192.168.1.20:8080/";
    assert(query("at+apps=" + hex(list)) == "OK\r");
    assert(config::load_apps(loaded) && loaded.data() == list);
    assert(query("AT+APPS?") == "+APPS:" + hex(list) + "\r");
    for (const char icon : std::string_view{"0123456789abcdefghijklmnopqrstuvwxyz"}) {
        const auto with_icon = list + "\t" + icon;
        assert(query("AT+APPS=" + hex(with_icon)) == "OK\r");
        assert(config::load_apps(loaded) && loaded.data() == with_icon);
        assert(query("AT+APPS?") == "+APPS:" + hex(with_icon) + "\r");
    }
    for (auto suffix : {"\t", "\t00", "\taa", "\t@", "\t-1", "\t2\t3", "\tX"}) {
        assert(query("AT+APPS=" + hex(list + suffix)) == "ERROR\r");
    }
    assert(query("AT+APPS=" + hex(list)) == "OK\r");
    for (auto invalid : {"AT+APPS", "AT+APPS=AA0", "AT+APPS=GG", "AT+APPS=00"}) {
        assert(query(invalid) == "ERROR\r");
    }
    for (auto invalid : {"X", "X\tjavascript:alert(0)", "X\thttp://user:pw@x/",
                         "X\thttp://", "\thttps://host", "X\thttps://x/\n", "\xff\thttps://x",
                         "X\r\thttps://x", "X\thttps://x\tY", "X\thttps://x y"}) {
        assert(query("AT+APPS=" + hex(invalid)) == "ERROR\r");
    }
    fake_nvs::fail_commit = true;
    assert(query("AT+APPS=") == "ERROR\r");
    assert(config::load_apps(loaded) && loaded.data() == list);
    fake_nvs::fail_commit = false;
    auto full = list;
    full.resize(config::kMaxAppBytes, 'a');
    assert(query("AT+APPS=" + hex(full)) == "OK\r");
    assert(query("AT+APPS=" + hex(full + "b")) == "ERROR\r");
    assert(query("AT+APPS?") == "+APPS:" + hex(full) + "\r");
    assert(query("AT+APPS=") == "OK\r");
    assert(config::load_apps(loaded) && loaded.front() == '\0');
    assert(query("AT+APPS?") == "+APPS:\r");
    fake_nvs::saved = "corrupt";
    assert(!config::load_apps(loaded));
    assert(query("AT+APPS?") == "ERROR\r");
}
