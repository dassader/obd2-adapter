#ifndef OBD2_AP_DHCP_H
#define OBD2_AP_DHCP_H

#include <stdint.h>
#include <string.h>

// ESP-IDF 6.1 advertises the AP itself when OFFER_DNS is disabled. Replace
// both unwanted options with DHCP padding, preserving all other option offsets.
static inline void obd2_local_dhcp_options(uint8_t* option, const uint8_t* end) {
    enum { kPad = 0, kRouter = 3, kDns = 6, kEnd = 255 };
    while (option < end && *option != kEnd) {
        if (*option == kPad) {
            ++option;
            continue;
        }
        if (end - option < 2 || end - option < 2 + option[1]) {
            return;
        }
        const size_t length = 2U + option[1];
        if (*option == kRouter || *option == kDns) {
            memset(option, kPad, length);
        }
        option += length;
    }
}

// The pinned lwIP server passes only the end pointer. At every hook site
// 'm' is the outgoing message and its options start with the DHCP magic cookie.
#define LWIP_HOOK_DHCPS_POST_APPEND_OPTS(netif, server, type, end_ptr)                             \
    obd2_local_dhcp_options(m->options + sizeof(magic_cookie), *(end_ptr));

#endif
