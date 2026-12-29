# RGB Strip Controller (`esp32-s3`) — Protocol & Design Spec

## Target Hardware
- **MCU:** Freenove ESP32-S3 N16R8 (`FNK0099K`, 16 MB Flash, 8 MB Octal PSRAM).
  - Flash mode must remain **DIO** (QIO conflicts with Octal PSRAM on ESP32-S3).
  - 2-slot `ota_0`/`ota_1` partition table reserved on 16 MB flash; OTA endpoint omitted in v1 (USB flash via ESP-IDF).
- **LED Strip:** KSIPZE `ST51_K2420` / `ST501` (3-channel RGB, Bluetooth LE + IR remote, non-addressable).

## Architecture Decisions
- **Direct Class A module on ESP32-S3:** Hub talks directly to the ESP32 over LAN/Tailscale HTTP with `Authorization: Bearer <token>` (no intermediate daemon on `opti-7040f`).
- **Autonomous-first:** Physical IR remote works regardless of ESP32/Hub; ESP32 stays reachable directly over Tailscale (`microlink`, no subnet routing) for both RGB control and emergency `POST /wol` when `opti-7040f` is off.
- **Persistent BLE + `release_ble`:** Strip allows 1 active BLE GATT client at a time. ESP32 holds a persistent connection for instant control and exposes a `release_ble` trigger (disconnects and pauses reconnect for 5 minutes) if the phone app is ever needed.
- **Config:** Gitignored `firmware/main/secrets.h` (template tracked in `secrets.example.h`).

## Codecs & Firmware Layout (Option 2)
- `firmware/main/proto/` (`proto.h`, `proto.c`) — pure C99 frame encode/decode, channel-order remap, integer brightness/hue/speed math, hex helpers, 23-mode grouped metadata (`group`, `color`), and perceptual gamma 2.2 LUT (`gamma_encode`, `gamma_decode`).
- `firmware/main/wol/` (`wol.h`, `wol.c`) — pure C99 MAC parser and 102-byte Wake-on-LAN magic packet builder.
- `firmware/main/ble/` (`rgb_ble.h`, `rgb_ble.c`) — persistent NimBLE GATT client with gamma 2.2 correction applied at the wire boundary.
- `firmware/main/net/` (`net.h`, `net.c`) — Wi-Fi STA, `microlink` Tailscale client, and UDP WoL broadcast.
- `firmware/main/http/` (`http.h`, `http.c`) — Hub Class A HTTP server (`/hub/{manifest,state,command}`) and `/wol`.
- [`test/test_proto.c`](../test/test_proto.c) — native host unit test suite.

## Simplified HappyLighting / Triones BLE Protocol
Distilled from `com.qh.blelight.a` / `a$d`:
- **Link:** Unbonded BLE GATT (no pairing/PIN/AES required). Pace writes ~40 ms.
- **Discovery prefixes:** `Triones`, `BRGlight`, `Light` (serial log prints all discovered devices when `RGB_TARGET_MAC` is unset).
- **Write:** Service `0000ffd5-0000-1000-8000-00805f9b34fb` → Char `0000ffd9-0000-1000-8000-00805f9b34fb` (`Write Without Response`).
- **Notify:** Service `0000ffd0-0000-1000-8000-00805f9b34fb` → Char `0000ffd4-0000-1000-8000-00805f9b34fb` (CCCD `0x2902 = 01 00`).

### Outbound Frames (`0000ffd9`)
| Command | Hex Frame | Len | Notes |
|---|---|---|---|
| Power ON | `CC 23 33` | 3 | |
| Power OFF | `CC 24 33` | 3 | |
| Static RGB | `56 RR GG BB 00 F0 AA` | 7 | Persistent; brightness pre-scaled into `RR/GG/BB` |
| Fast RGB | `78 RR GG BB 00 F0 EE` | 7 | Non-persistent; `00 00 00` mapped to `10 05 05`; used during rapid drags & future music sync |
| Built-in Mode | `BB MM SS 44` | 4 | `MM`: `0x25..0x38` or `0x61..0x63` (23 modes); `SS`: `0x01` (fast) .. `0x1F` (slow) |
| Query Status | `EF 01 77` | 3 | Triggers 12-byte `0x66` reply on `0000ffd4` |

### Inbound Status Notification (`0000ffd4`, 12 bytes)
- `data[0] == 0x66`
- `data[2]` — Power (`0x23` = ON, `0x24` = OFF)
- `data[3]` — Mode (`0x41` = static RGB, else built-in mode byte)
- `data[5]` — Speed delay byte (`0x01` fastest)
- `data[6..8]` — Current brightness-scaled `R`, `G`, `B` (wire channel order configurable via `order_t`)
- `data[9]` — `W` channel (unused on 3-channel RGB)

> Note: The human-readable slugs for the 23 built-in modes (`0x25..0x38`, `0x61..0x63`) and `WIRE_SPEED_MAX = 31` follow standard Triones conventions and should be visually confirmed on the strip once connected.

## Hub Class A HTTP Contract
All endpoints require `Authorization: Bearer <token>`:
- `GET /hub/manifest` — Returns Hub `Manifest` JSON (`id: "rgb"`, `name: "Room Lights"`, `group: "Room"`):
  - `power` (`bool`, `rw`, `prominence: "header"`)
  - `mode` (`enum`, `rw`, `prominence: "primary"` — grouped expanding pills: `Static | Fade | Pulse | Strobe | Jump` with per-option accent colors)
  - `color` (`string`, `format: "color"`, `rw`, `prominence: "primary"`, `visibleWhen: mode == "static"`)
  - `brightness` (`number`, `0..100%`, `rw`, `prominence: "primary"`, `visibleWhen: mode == "static"`)
  - `speed` (`number`, `1..100%`, `rw`, `prominence: "primary"`, `visibleWhen: mode != "static"`)
  - `ble_connected` (`bool`, `ro`, `prominence: "secondary"`)
  - `release_ble` (`trigger`, `wo`, `prominence: "secondary"`)
  - `wake_opti` (`trigger`, `wo`, `prominence: "secondary"`)
- `GET /hub/state` — Returns Hub `State` JSON (`values` + `updatedAtMs`).
- `POST /hub/command` — Accepts `{ "entity": "...", "value": ... }`, applies via BLE/WoL, returns Hub `CommandResult` JSON.
- `POST /wol` — Direct WoL trigger for `opti-7040f` (usable over Tailscale when `opti` is powered off).
