# E290 v2.7.0 validation

Validation date: 2026-11-07.

## Regression and native tests

- Reproduced the original BLE verifier compile defect with a preferences type
  containing no Wi-Fi members.
- `python3 tests/wifi_persistence/run.py`: passed BLE-only, Wi-Fi-only, and
  combined configurations using the actual preference serializer and verifier.
  Covers restart round trips, failed writes/reads, truncated/stale data, altered
  name/Wi-Fi/mode fields, escaped credentials, missing-mode migration, and BLE
  fallback when Wi-Fi is disabled or its SSID is absent.
- `python3 tests/lora_sender/run.py`: passed the existing portable sender tests,
  including image/session checks, fault/bounds handling, button timing, 2,000
  HMAC frame comparisons, and a maximum-size image digest comparison.

## Firmware builds

All four environments compiled and linked successfully using the project-pinned
Espressif32 6.11.0 / Arduino ESP32 2.0.17 toolchain and library declarations.

| Environment | Result | Application bytes / partition bytes |
|---|---|---|
| Heltec_E290_companion_ble | PASS | 1,302,261 / 3,080,192 |
| Heltec_E290_companion_wifi_ota | PASS | 1,121,045 / 3,080,192 |
| Heltec_E290_companion_ble_wifi_ota | PASS | 1,687,433 / 3,080,192 |
| Heltec_E290_companion_ble_wifi_ota_8MB | PASS | 1,687,433 / 3,080,192 |

PlatformIO configuration resolution confirmed that both new targets include the
BLE and Wi-Fi definitions, shared OTA sources, and matching flash/partition settings.
Compiler packages were downloaded from verified fallback mirrors after initial
mirror checksum failures. No dependency versions or partition sizes were changed.

## Physical validation still required

No E290 was attached to this workspace. Check BLE pairing, Wi-Fi association,
CLI reconnection after restart, BOOT page selection, USER OTA shortcut, and an
actual LoRa firmware transfer on your hardware. Cross-language bootloader tests
were not run because the paired bootloader source was not supplied.
