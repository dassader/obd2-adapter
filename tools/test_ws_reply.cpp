#include "ws_reply.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <string>
#include <string_view>

int main() {
    using namespace obd2::link::detail;
    ReplyFrame frame{};
    for (auto length : std::array<std::size_t, 7>{0, 1, 125, 126, 255, 256, 512}) {
        const std::string payload(length, 'A');
        const auto packet = encode_reply(payload, frame);
        assert(static_cast<unsigned char>(packet[0]) == 0x81);
        if (length <= 125) {
            assert(static_cast<unsigned char>(packet[1]) == length);
            assert(packet.substr(2) == payload);
        } else {
            assert(packet[1] == 126);
            assert(static_cast<unsigned char>(packet[2]) == length / 256);
            assert(static_cast<unsigned char>(packet[3]) == length % 256);
            assert(packet.substr(4) == payload);
        }
    }
    constexpr std::string_view binary{"\0>\xff\r", 4};
    const auto packet = encode_reply(binary, frame);
    assert(static_cast<unsigned char>(packet[0]) == 0x82);
    assert(packet.substr(2) == binary);
    assert(encode_reply(std::string(513, 'x'), frame).empty());
}
