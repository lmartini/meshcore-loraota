# E290 companion and LoRa OTA sender

Use `Heltec_E290_companion_ble_wifi_ota` for the combined companion, or
`Heltec_E290_companion_wifi_ota` for Wi-Fi. `_8MB` alternatives exist; choose the
actual flash size. The amplified-radio variant is `Heltec_E290_2W`; consult its
[hardware and power-setting guide](../variants/heltec_e290_2w/README.txt).

```sh
pio run -e Heltec_E290_companion_ble_wifi_ota
pio run -e Heltec_E290_companion_ble_wifi_ota -t upload
```

These are companion builds, not the older sensor-based dedicated sender.
Normal companion operation resumes on leaving sender mode. In sender mode the
radio is dedicated to OTA and normal BLE/IP companion interfaces are suspended.
Use the local buttons or USB text CLI to control the transfer. Do not rely on a
TCP/BLE session remaining connected after `ota sender`.

## Wi-Fi and USB CLI

USB text CLI is 115200 baud in the OTA companion build:

```text
set wifi.ssid YOUR_SSID
set wifi.pwd YOUR_PASSWORD
set wifi.enabled 1
reboot
get wifi.status
get wifi.ip
get storage
```

The normal companion IP service uses the framed MeshCore protocol, not Telnet.
Wi-Fi preferences belong to companion storage; firmware files belong to a separate
OTA volume. If a settings command reports a flash save/verification error, fix the
partition/filesystem problem before rebooting. Do not format the firmware volume
as a substitute for installing the correct companion partition layout.

A layout change requires a full local installation including the partition table.
Back up existing data first. Select the actual 8MB/16MB environment; do not force
format past a flash-size mismatch. Exact partition definitions live with the
variant's build configuration, and are part of each release's compatibility.

## Use the sender

1. Preload the correct application-only `.bin` via USB file-transfer mode. Safely
   eject the drive and return storage ownership to the application.
2. In companion mode, arm the receiver through its authenticated management CLI:
   `start loraota 912.000 600`. Retain/capture the returned session key.
3. Use the local sender menu or `ota sender 912.000`.
4. Choose a discovered receiver with a known session, or a saved target; select
   the correct file and confirm sending.
5. After completion or cancellation return with `ota companion` or the menu.
   Verify the remote application after a successful transfer.

The physical labels are **USER on the left, BOOT on the right**. In the sender,
BOOT advances and USER selects; hold actions confirm/cancel as shown on screen.
Use Frequency and GFSK menu entries to choose the discovery channel and enable
optional GFSK. A saved receiver retains its own session frequency.
E-paper refresh is limited to reduce interference with ACK turnaround.

```text
ota status
ota freq 912.000
ota targets
ota target 1
ota cancel
ota companion
```

The [fork guide](fork-guide.md) explains session export/import, private-channel
handoff and the shared adaptive-speed/recovery policy. Discovery beacons identify
sessions; they do not broadcast the raw key. Discovery and transfer use the
configured direct frequency, not necessarily the normal mesh channel.

An interrupted receiver write may require a complete retry using the saved
session. Cancelling or changing sender does not restore an overwritten receiver
application. Keep access to a supported recovery method during initial testing.

For battery cutoff, recovery and persistence, see the separate
[E290 battery guide](e290_companion_battery_protection.txt). INA3221 LTO selection
in this fork is currently the nRF52 repeater/sensor feature, not an E290 feature.
