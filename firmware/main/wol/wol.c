#include "wol.h"

#include <string.h>

static int hex_val(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

bool wol_parse_mac(const char *text, uint8_t out[6]) {
    uint8_t mac[6];
    char sep = '\0';
    bool nonzero = false;

    if (!text || !out) return false;
    while (*text == ' ' || *text == '\t') text++;

    for (size_t i = 0; i < 6u; i++) {
        int hi = hex_val((unsigned char)text[0]);
        int lo = (hi >= 0) ? hex_val((unsigned char)text[1]) : -1;
        if (hi < 0 || lo < 0) return false;
        mac[i] = (uint8_t)((hi << 4) | lo);
        nonzero |= (mac[i] != 0u);
        text += 2;

        if (i < 5u) {
            if (*text != ':' && *text != '-') return false;
            if (sep != '\0' && *text != sep) return false;
            sep = *text++;
        }
    }

    while (*text == ' ' || *text == '\t') text++;
    if (*text != '\0') return false;
    if (!nonzero || (mac[0] & 1u)) return false;

    memcpy(out, mac, 6u);
    return true;
}

size_t wol_build_packet(const uint8_t mac[6], uint8_t out[WOL_PACKET_LEN]) {
    if (!mac || !out) return 0u;
    memset(out, 0xFF, 6u);
    for (size_t i = 0; i < 16u; i++) {
        memcpy(out + 6u + i * 6u, mac, 6u);
    }
    return WOL_PACKET_LEN;
}