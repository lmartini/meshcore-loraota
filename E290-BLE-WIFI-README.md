# E290 BLE / Wi-Fi companion with LoRa OTA sender — v2.7.0

## Build

Run from the extracted project root using your existing PlatformIO installation:

```tcsh
~/.venvs/meshcore/bin/pio run -e Heltec_E290_companion_ble_wifi_ota
```

Other environments:

- `Heltec_E290_companion_ble`: BLE-only OTA companion (build defect fixed).
- `Heltec_E290_companion_wifi_ota`: existing Wi-Fi-only OTA companion.
- `Heltec_E290_companion_ble_wifi_ota_8MB`: combined build for 8 MB flash.

The normal combined environment targets 16 MB flash. The partition layout is unchanged
from the corresponding uploaded OTA companion build. Do not erase flash when updating
an existing compatible installation if you want to retain settings and OTA sessions.
An old firmware using a different partition layout needs the matching partition table;
back up its configuration before changing layouts.

## CLI

USB CDC remains a text management CLI at 115200 in both modes:

```tcsh
~/.venvs/meshcore/bin/pio device monitor -p /dev/ttyACM0 -b 115200
```

Enter these as device commands (not Linux shell commands):

```text
get connection
set wifi.ssid Your network name
set wifi.pwd Your network password
set connection wifi
```

The last command saves and verifies the selection, then restarts automatically.
Reconnect after restart. To return to BLE:

```text
set connection ble
```

`get connection` reports the running mode, saved mode, and pending restart state.
Wi-Fi uses the existing TCP companion protocol on port 5000. Wi-Fi credentials
are retained when switching to BLE. Selecting Wi-Fi also sets `wifi.enabled=1`.
Existing `set wifi.*` commands retain their reboot-to-apply behavior.

The combined build defaults to BLE when no mode has been saved, including when
upgrading from a Wi-Fi-only build. If saved Wi-Fi mode has no effective SSID or
Wi-Fi is disabled, startup falls back to BLE. Incorrect credentials or an absent
access point do not trigger automatic fallback: use the buttons or USB CLI.

## E290 display and buttons

- Tap **BOOT (GPIO0)** to cycle companion pages.
- On **Companion connection**, the display shows the active mode and the proposed switch.
- Hold BOOT for approximately one second, then release, to save and restart into the other mode.
- Configure Wi-Fi credentials through the CLI before selecting Wi-Fi.
- The initial eight-second BOOT long-press rescue behavior is retained; wait until after
  that interval to use the switch page.
- **USER (GPIO21)** held for two seconds retains its existing OTA sender shortcut.

The home page shows the BLE PIN/client state in BLE mode and Wi-Fi/IP/client state
in Wi-Fi mode. Only one wireless companion interface starts. USB management remains
available in either mode. This is a reboot-based switch, not a live handover.

Mode changes are rejected while OTA sender mode is active or transitioning.
Return with `ota companion` (after completing/cancelling a transfer and safely
ending USB file export) before switching. Pending transport restart blocks new
OTA entry, and reboot waits for both physical buttons to be released.

## Changes

- Fixed `WifiPrefsPersistence.h` referencing absent Wi-Fi members in BLE-only builds.
- Added persistent `comp.connection` selection, verified after saving.
- Added combined 16 MB and 8 MB PlatformIO environments.
- Added `get connection` and `set connection ble|wifi`, shared by CLI and display UI.
- Kept LoRa OTA protocol, image storage, session storage and partition layout intact.
- Updated the reported companion version to `v1.18.0-LoraOTA-v2.7.0`.

## Validation

See `E290-VALIDATION.md` for build and test results. Physical E290, phone pairing,
Wi-Fi association and LoRa OTA transfer require device testing.
