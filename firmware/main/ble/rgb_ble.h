/* Persistent NimBLE GATT client for HappyLighting / Triones BLE RGB strips. */
#ifndef RGB_BLE_H
#define RGB_BLE_H

#include "proto.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  bool connected;
  bool released;
  bool power;
  uint8_t mode_code; /* MODE_STATIC (0x41) or built-in mode byte */
  uint8_t speed_pct; /* 1..100 */
  uint8_t hue_r;
  uint8_t hue_g;
  uint8_t hue_b;
  uint8_t brightness_pct; /* 0..100 */
  int64_t updated_ms;
  char peer_mac[18];
  char peer_name[32];
} ble_state_t;

/* Start NimBLE host, scan/connect to target_mac (or first
 * Triones/BRGlight/Light if empty). */
void ble_init(const char *target_mac, order_t order);

/* Thread-safe live state snapshot. */
void ble_get_state(ble_state_t *out);
bool ble_is_connected(void);

/* Control commands (return false if disconnected or invalid).
 * When fast=true, sends non-persistent 78..EE and commits 56..AA after 500 ms
 * idle. */
bool ble_set_power(bool on);
bool ble_set_color(uint8_t r, uint8_t g, uint8_t b, bool fast);
bool ble_set_brightness(uint8_t pct, bool fast);
bool ble_set_mode(uint8_t mode_code);
bool ble_set_speed(uint8_t speed_pct);
bool ble_query_status(void);

/* Disconnect and pause auto-reconnect for pause_sec so phone app can connect.
 */
void ble_release(uint32_t pause_sec);
void ble_resume(void);

#endif /* RGB_BLE_H */
