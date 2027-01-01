# RGB-Wol — Roadmap

**Current Finalized Version:** `v1.0.0` *(Closed 2026-12-31 — commit `9938f52`, ESP-IDF `v6.1.1`)*

---

## `v1.0.0` *(Shipped & Closed — 2026-12-31)*
- [x] Freenove ESP32-S3 N16R8 firmware (`DIO` flash, `16 MB` flash / `8 MB` Octal PSRAM, dual `ota_0`/`ota_1` partition table)
- [x] Persistent unbonded NimBLE GATT client to KSIPZE/Triones strip (`QHM-*`) with 40 ms write pacing and 5-minute `release_ble` trigger
- [x] Pure C99 Triones protocol codec (`proto.c`), 23 grouped modes (`Static`, `Fade`, `Pulse`, `Strobe`, `Jump`), integer brightness/speed math, configurable channel order, and perceptual gamma 2.2 LUT
- [x] Wi-Fi STA + direct MicroLink Tailscale connectivity (`esp32-rgb` / `rgb.mgt.home`, `100.118.239.60`)
- [x] Hub Class A HTTP API (`/hub/{manifest,state,command}` with module ID `"rgb-wol"`) and direct `POST /wol` Wake-on-LAN endpoint protected by constant-time Bearer token auth
- [x] Native host C99 unit tests (`test/test_proto.c`) and tracked `scripts/pre-push` hook

---

## Next Version Plan (`v1.1.0` — Planning)

*Suggestions and ideas discussed after closing `v1.0.0` will be tracked here before implementation.*

- [ ] OTA firmware updates over HTTP/Tailscale (utilizing existing `ota_0`/`ota_1` partitions)
