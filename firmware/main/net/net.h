/* Wi-Fi STA, Tailscale (microlink), and Wake-on-LAN UDP transport. */
#ifndef NET_H
#define NET_H

#include <stdbool.h>

/* Start Wi-Fi STA; once IP is acquired, starts microlink if ts_auth_key is set.
 */
void net_init(const char *wifi_ssid, const char *wifi_pass,
              const char *ts_auth_key, const char *ts_hostname);

/* Broadcast 3x 102-byte WoL magic packets (255.255.255.255:9) for mac_str. */
bool net_send_wol(const char *mac_str);

#endif /* NET_H */
