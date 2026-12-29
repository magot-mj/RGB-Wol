/* Minimal Wake-on-LAN MAC parser and magic-packet builder (pure C99). */
#ifndef WOL_H
#define WOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WOL_PACKET_LEN 102u

/* Parse "AA:BB:CC:DD:EE:FF" or "aa-bb-cc-dd-ee-ff" into 6 bytes.
 * Rejects mixed separators, all-zero, and multicast (bit 0 of byte 0 set). */
bool wol_parse_mac(const char *text, uint8_t out[6]);

/* Build 102-byte WoL magic packet: 6x 0xFF followed by 16x mac[6].
 * Returns WOL_PACKET_LEN (102) on success, 0 on null args. */
size_t wol_build_packet(const uint8_t mac[6], uint8_t out[WOL_PACKET_LEN]);

#ifdef __cplusplus
}
#endif

#endif /* WOL_H */
