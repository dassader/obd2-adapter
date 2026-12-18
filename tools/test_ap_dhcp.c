#include "ap_dhcp.h"

#include <assert.h>

// Exercise the same hook as the pinned server, just before it appends END.
static void check_reply(uint8_t type, const uint8_t* removed, size_t length) {
    const uint32_t magic_cookie = 0x63538263;
    const uint8_t prefix[] = {
        99, 130, 83, 99,        // Magic cookie
        53, 1, type,            // Message type
        1, 4, 255, 255, 255, 0, // Subnet mask
        51, 4, 0, 0, 28, 32,    // Lease time
        54, 4, 192, 168, 4, 1,  // Server identifier
    };
    const uint8_t suffix[] = {43, 2, 3, 6}; // Option codes inside a value must survive.
    struct message {
        uint8_t options[64];
    } reply = {0};
    struct message* m = &reply;
    assert(sizeof(prefix) + length + sizeof(suffix) < sizeof(m->options));
    memcpy(m->options, prefix, sizeof(prefix));
    uint8_t* start = m->options + sizeof(prefix);
    memcpy(start, removed, length);
    memcpy(start + length, suffix, sizeof(suffix));
    uint8_t* end = start + length + sizeof(suffix);
    *end = 0xff; // Guard the first byte beyond the supplied range.

    LWIP_HOOK_DHCPS_POST_APPEND_OPTS(NULL, NULL, type, &end)
    assert(end == start + length + sizeof(suffix) && *end == 0xff);
    assert(memcmp(m->options, prefix, sizeof(prefix)) == 0);
    for (size_t i = 0; i < length; ++i) {
        assert(start[i] == 0);
    }
    assert(memcmp(start + length, suffix, sizeof(suffix)) == 0);
}

int main(void) {
    const uint8_t defaults[] = {3, 4, 192, 168, 4, 1, 6, 4, 192, 168, 4, 1};
    const uint8_t dns_only[] = {0, 6, 8, 192, 168, 4, 1, 192, 168, 4, 2};
    check_reply(2, defaults, sizeof(defaults)); // OFFER
    check_reply(5, defaults, sizeof(defaults)); // ACK
    check_reply(5, dns_only, sizeof(dns_only));

    uint8_t nak[] = {53, 1, 6, 255, 3, 1, 6};
    const uint8_t unchanged[] = {53, 1, 6, 255, 3, 1, 6};
    obd2_local_dhcp_options(nak, nak + sizeof(nak));
    assert(memcmp(nak, unchanged, sizeof(nak)) == 0);

    uint8_t truncated[] = {6, 4, 192};
    for (size_t size = 0; size <= sizeof(truncated); ++size) {
        obd2_local_dhcp_options(truncated, truncated + size);
    }
    assert(truncated[0] == 6 && truncated[1] == 4 && truncated[2] == 192);
    return 0;
}
