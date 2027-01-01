# RGB-Wol — ESP32-S3 Room RGB Strip Controller & Wake-on-LAN

Pure-C **ESP-IDF v6.1** firmware for a **Freenove ESP32-S3 N16R8** that controls a **KSIPZE / Triones BLE RGB LED strip** (`QHM-*`) directly over unbonded Bluetooth LE GATT and exposes a **Hub Class A HTTP API** (`/hub/{manifest,state,command}`) plus a **Wake-on-LAN** endpoint (`/wol`) over Wi-Fi and **Tailscale** (`microlink`).

## Features

- **Autonomous-First:** Physical IR remote always works regardless of ESP32 or Hub availability.
- **Direct Tailscale Access (`microlink`):** Reachable directly on your Tailnet (no subnet routing required) for both lighting control and emergency `POST /wol` when `opti-7040f` is powered off.
- **Persistent NimBLE GATT Client:** Holds a single active connection with 40 ms write pacing, perceptual gamma 2.2 LUT correction at the wire boundary, and a `release_ble` trigger (disconnects for 5 minutes) if you ever need the phone app.
- **23 Built-In Modes:** Grouped cleanly into `Static`, `Fade`, `Pulse`, `Strobe`, and `Jump` with integer brightness/speed math and configurable wire channel order (`ORDER_RGB`, `ORDER_GRB`, etc.).
- **Zero-Dependency Pure C99 Codecs:** Protocol encoding/decoding and WoL packet building compile and unit-test natively on Linux with `gcc`.

## Hardware

- **Board:** Freenove ESP32-S3 N16R8 (`FNK0099K`, 16 MB Flash, 8 MB Octal PSRAM — keep flash mode `DIO`).
- **LED Strip:** KSIPZE `ST51_K2420` / `ST501` (3-channel RGB, BLE + IR remote).

## Repository Layout

```text
rgb-wol/
├── docs/
│   └── PROTOCOL.md          # Simplified Triones BLE protocol & HTTP spec
├── scripts/
│   └── pre-push             # Local pre-push hook (secret guard + host unit tests)
├── firmware/
│   ├── components/          # microlink & wireguard_lwip (external/local)
│   ├── sdkconfig.defaults   # DIO flash, NimBLE, PSRAM, 16 MB partition defaults
│   └── main/
│       ├── main.c           # App startup (NVS, BLE, Wi-Fi/Tailscale, HTTP)
│       ├── secrets.example.h
│       ├── proto/           # Pure C99 Triones frame codec, modes, gamma LUT
│       ├── wol/             # Pure C99 MAC parser & 102-byte WoL packet builder
│       ├── ble/             # Persistent NimBLE GATT client (rgb_ble.c)
│       ├── net/             # Wi-Fi STA, microlink Tailscale, UDP WoL broadcast
│       └── http/            # Hub Class A HTTP server + /wol endpoint
└── test/
    └── test_proto.c         # Native host unit tests for proto + wol
```

## Configuration (`secrets.h`)

Copy the template to the gitignored `secrets.h` and fill in your values:

```sh
cp firmware/main/secrets.example.h firmware/main/secrets.h
```

| Macro | Purpose |
| :--- | :--- |
| `WIFI_SSID` / `WIFI_PASS` | 2.4 GHz Wi-Fi credentials |
| `TS_AUTH_KEY` | Tailscale auth key (never commit real keys) |
| `TS_HOSTNAME` | Tailscale node name (e.g. `esp32-s3` or `esp32-rgb`) |
| `HUB_BEARER_TOKEN` | Shared bearer token checked in constant time on all HTTP routes |
| `OPTI_MAC` | Target MAC address for `POST /wol` (`AA:BB:CC:DD:EE:FF`) |
| `RGB_TARGET_MAC` | Leave `""` to auto-discover by prefix and print seen BLE devices; pin MAC once known |
| `RGB_CHANNEL_ORDER` | `ORDER_RGB` (default), `ORDER_GRB`, `ORDER_BRG`, etc. |

## Testing & Building

### Local Pre-Push Hook

Install the tracked hook (`scripts/pre-push`, which blocks accidental `secrets.h` / `tskey-auth-` / private key pushes and runs host unit tests):

```sh
ln -sf ../../scripts/pre-push .git/hooks/pre-push
```

### Host Unit Tests (`gcc`, no hardware needed)

```sh
gcc -std=c99 -Wall -Wextra -Werror -Ifirmware/main/proto -Ifirmware/main/wol \
    test/test_proto.c firmware/main/proto/proto.c firmware/main/wol/wol.c \
    -o /tmp/test_proto && /tmp/test_proto && rm -f /tmp/test_proto
```

### ESP-IDF Build, Flash & Monitor

With ESP-IDF v6.1 activated:

```sh
cd firmware
idf.py set-target esp32s3   # first time only
idf.py build
idf.py flash monitor        # exit monitor with Ctrl+]
```

## Hub Integration & WoL

Register in Hub (`~/.local/share/hub/modules.d/rgb-wol.json`):

```sh
hub ctl module add rgb-wol \
  --url http://rgb.mgt.home/hub \
  --token "<HUB_BEARER_TOKEN>"
```

Trigger Wake-on-LAN directly over Tailscale:

```sh
curl -X POST http://rgb.mgt.home/wol \
  -H "Authorization: Bearer <HUB_BEARER_TOKEN>"
```

## Documentation

- **[Protocol & Firmware Spec](docs/PROTOCOL.md)** — BLE GATT UUIDs, frame formats, gamma LUT, and Hub Class A manifest/state/command contract.
- **[Roadmap](docs/ROADMAP.md)** — Shipped `v1.0.0` milestone and next-version plan.
