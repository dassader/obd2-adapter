#include "config_nvs/nvs_store.hpp"
#include "identity_commands.hpp"
#include "identity_queries.hpp"
#include "identity_settings.hpp"
#include "nvs.h"
#include "session_settings.hpp"

#include <cassert>
#include <iostream>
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
std::string query(config::IdentityStore& storage, std::string_view input) {
    cmd::State state{};
    state.linefeeds = false;
    Capture out;
    cmd::Replies replies{out, state};
    const cmd::Command command{input};
    const auto token = command.canonical();
    if (token.starts_with("AT+ID")) {
        assert(identity_settings(token, storage, replies).delivered);
    } else if (const auto setter = cmd::apply_identity(command, &storage, replies)) {
        assert(setter->delivered);
    } else {
        const auto response = cmd::apply_identity_query(token, &storage, replies);
        assert(response && response->delivered);
    }
    assert(out.text.ends_with('\r'));
    out.text.pop_back();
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
int main(int argc, char** argv) {
    config::NvsStore board;
    fake_nvs::records = {
        {"obd2_board", "ports_v1"}, {"obd2_xyz", "unrelated"}, {"link_ap", "identifier"}};
    if (argc > 1) {
        const std::string_view test{argv[1]};
        fake_nvs::records.push_back({"obd2_old", "ati_id"});
        fake_nvs::blobs["ati_id"] = "Stored name";
        if (test == "ambiguous") {
            fake_nvs::records.push_back({"obd2_alt", "proto_record"});
            assert(query(board, "ATI") == "?" && fake_nvs::opened.empty());
            return 0;
        }
        if (test == "current") {
            fake_nvs::records.push_back({"obd2_commands", "description"});
        }
        assert(query(board, "ATI") == "Stored name");
        assert(fake_nvs::opened == (test == "current" ? "obd2_commands" : "obd2_old"));
        return 0;
    }
    assert(query(board, "ATI") == "ESP32");
    assert(query(board, "STI") == "ESP32");
    assert(query(board, "STMFR") == "?");
    assert(query(board, "AT@1") == "ESP32 TWAI");
    assert(query(board, "AT+ID?") == "+ATI:4553503332\r+STI:4553503332\r+STMFR:");
    assert(fake_nvs::blobs.empty());
    assert(fake_nvs::opened == "obd2_commands");
    assert(query(board, "STSATI Existing Name") == "OK");
    assert(query(board, "STS@1 Description") == "OK");
    SessionSettings parallel{board};
    assert(query(parallel, "ATI") == "Existing Name");
    const std::string name = "  КБ «Тест», a|b > c  ";
    assert(query(board, "AT+ID=STMFR," + hex(name)) == "OK");
    assert(query(board, "AT+ID=STI," + hex("Rev  1.2")) == "OK");
    assert(query(board, "ATI") == "Existing Name");
    assert(query(board, "AT+ID=ATI," + hex("My Adapter")) == "OK");
    config::NvsStore reloaded;
    assert(query(reloaded, "ATI") == "My Adapter");
    assert(query(reloaded, "STI") == "Rev  1.2");
    assert(query(reloaded, "STMFR") == name);
    assert(query(reloaded, "AT@1") == "Description");
    assert(query(reloaded, "AT+ID?").ends_with("+STMFR:" + hex(name)));
    assert(query(parallel, "STMFR") == name);
    assert(query(parallel, "STI") == "Rev  1.2");
    assert(query(parallel, "ATI") == "My Adapter");
    assert(query(parallel, "STSATI Local") == "OK");
    assert(query(parallel, "ATI") == "Local");
    assert(query(board, "ATI") == "My Adapter");
    for (auto invalid :
         {"0", "GG", "00", "0D", "0A", "7F", "80", "C0AF", "EDA080", "F4908080", "F09F"}) {
        assert(query(board, std::string{"AT+ID=STMFR,"} + invalid) == "ERROR");
    }
    assert(query(board, "AT+ID=STI," + hex(std::string(32, 'A'))) == "ERROR");
    assert(query(board, "AT+ID=STMFR," + hex(std::string(48, 'B'))) == "ERROR");
    assert(query(board, "STMFR") == name);
    fake_nvs::fail_commit = true;
    assert(query(board, "AT+ID=STMFR,") == "ERROR");
    assert(query(board, "STMFR") == name);
    fake_nvs::fail_commit = false;
    assert(query(board, "AT+ID=STMFR,3F") == "OK");
    assert(query(board, "AT+ID?").ends_with("+STMFR:3F"));
    assert(query(board, "AT+ID=STMFR,") == "OK");
    assert(query(board, "AT+ID?").ends_with("+STMFR:"));
    assert(query(reloaded, "STMFR") == "?");
    assert(query(parallel, "STMFR") == "?");
    assert(query(board, "STI") == "Rev  1.2");
    std::cout << "OK: identity defaults, NVS, overrides, UTF-8, clearing and errors\n";
}
