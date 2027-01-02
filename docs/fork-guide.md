# Fork user guide

This guide describes the source in the v1.18-based LoRa OTA fork. Environment
names come from `variants/*/platformio.ini`; presence here is not a claim that
every board has completed hardware testing.

## Build selection

| Device / purpose | Example environment |
| --- | --- |
| RAK4631 receiver | `RAK_4631_repeater`, `RAK_4631_sensor`, `RAK_4631_room_server` |
| RAK3401 receiver | `RAK_3401_repeater`, `RAK_3401_sensor`, `RAK_3401_room_server` |
| XIAO nRF52 receiver | `Xiao_nrf52_repeater`, `Xiao_nrf52_sensor` |
| E290 companion sender, BLE/Wi-Fi | `Heltec_E290_companion_ble_wifi_ota` |
| E290 Wi-Fi companion sender | `Heltec_E290_companion_wifi_ota` |
| E290 8MB companion sender | `Heltec_E290_companion_ble_wifi_ota_8MB` |
| E290 amplified-radio companion | `Heltec_E290_2W` |
| Wio Tracker L1 Pro sender | `WioTrackerL1Pro_companion_ble_ota` |
| T-Echo Card CLI sender | `LilyGo_T-Echo_Card_companion_ble_ota` |
| ThinkNode M1 CLI/display sender | `ThinkNode_M1_companion_ble_ota` |
| XIAO S3 WIO LoRaOTA receivers | `Xiao_S3_WIO_sensor_loraota`, `Xiao_S3_WIO_repeater_loraota` |
| SenseCAP Solar LoRaOTA receiver | `SenseCap_Solar_repeater_loraota` |

Check the variant INI before choosing additional receiver environments (including
SenseCAP Solar and ESP32 OTA configurations). ESP32 OTA uses application/partition
support, not an Adafruit nRF52 bootloader. Do not mix firmware between MCU families.
The Wio Tracker L1 Pro sender in this tree uses nRF52/QSPI code, not ESP32 storage.

```sh
pio run -e RAK_4631_repeater
pio run -e WioTrackerL1Pro_companion_ble_ota
```

Use the PlatformIO environment's upload procedure or the release-specific
installation instructions. A new ESP32 partition layout requires installation
of the partition table as well as the application. Preserve node settings and
firmware files before formatting or changing layouts.

## Receiver update sequence

1. Install the paired board-specific receiver bootloader/application where required.
2. Preload the sender with the correct application-only `.bin` image. Do not use a
   bootloader/SoftDevice ZIP, UF2, HEX, or merged ESP32 flash image as an nRF52 payload.
3. In the authenticated receiver administration CLI, issue:

   ```text
   start loraota 912.000 600
   ```

4. Retain the complete reply and its 32-hex-digit session key. The paired companion
   can capture the reply to an outgoing arm command; discovery alone does not
   supply the key. The nRF52 reply advertises a ten-second transition grace period.
5. Enter sender mode, select the receiver/session and matching firmware, and send.
6. Verify the updated receiver's version and operation after the companion returns.
   A successful direct transfer starts a 30-second wait for beacon silence on
   the same frequency. Each recognized LoRaOTA beacon restarts the wait,
   including receivers without a saved session. Use `ota companion` to exit
   immediately. Leaving the result screen for another operation cancels the
   timer. Failed and cancelled transfers remain in sender mode.

Read [receiver details](lora-ota.md). An interrupted single-bank nRF52 application
write cannot restore the old application. Retain the session and retry with the
paired recovery-capable bootloader; USB/BLE recovery depends on installed support.

## Radio speed and transfer recovery

The shared adaptive sender is `examples/simple_sensor/lora_sender/Protocol.cpp`.
Companion transports enable adaptive operation; do not infer that an older
standalone sender has the same transport behavior merely from shared code.

| Level | Mode |
| --- | --- |
| 0 | LoRa SF7 / BW250 / CR4/5 |
| 1 | LoRa SF6 / BW250 / CR4/5 |
| 2 | LoRa SF5 / BW250 / CR4/5 |
| 3 | LoRa SF5 / BW500 / CR4/5 |
| 4 | Optional GFSK 300 kbit/s, 75 kHz deviation, approximately 467 kHz RX bandwidth |

Discovery/recovery starts at robust LoRa. After the first acknowledged data block,
the sender can fast-start at its current LoRa speed ceiling. Normal LoRa upshifts
require 20 clean DATA acknowledgements; entry/re-entry from SF5/BW500 to GFSK
requires 50. GFSK is optional and verifies three authenticated round-trip probes.
Five retry events request a downshift. More serious link/control failures return
to robust discovery settings after a recovery pause rather than just one step.

Configuration ACK timeout is 2s; the radio-switch guard is 500ms. Link recovery
normally waits 12s to allow the paired receiver's 10s fallback. Adaptive mode
aborts after 120s without firmware progress. These are different timers; a pause
does not necessarily mean the whole transfer has failed. Consult the source for
per-packet retry timing and release notes for paired receiver requirements.

## Companion controls and CLI

E290 and Wio use their display/menu and USB CLI for sender operation. T-Echo Card
and ThinkNode M1 additionally expose the richer `cli_ota` command family. In
E290/Wio sender mode the normal BLE/IP companion interfaces are suspended; use
local controls/USB. The nRF CLI sender builds keep BLE available for local CLI
control. Mesh chat forwarding is not running on the radio used for firmware.

Common local sender commands include:

```text
ota status
ota targets
ota sender 912.000
ota target 1
ota cancel
ota companion
```

For T-Echo Card / ThinkNode M1:

```text
ota help
ota help 2
ota help 3
ota help 4
ota files
ota select RAK4631_REPEATER.bin
ota fsk on
ota send
ota progress
ota rf
ota error
```

The richer CLI also supplies `ota put begin/data/end` file upload and storage
inspection. Use its help for arguments. Those commands are not advertised as
universal across E290/Wio implementations. Use the device's menu for GFSK and
file selection where no corresponding CLI command exists.

USB mass-storage and local firmware reads have exclusive ownership. Eject safely
and leave USB file-transfer mode before selecting/sending firmware. Formatting
storage erases the firmware volume; it is not an ordinary Wi-Fi setup step.
For Wio, a missing QSPI device is a storage fault, not an instruction to repeatedly
format. ThinkNode M1 is e-paper: display updates are intentionally limited.

## Transfer sessions and changing sender

Saved sessions persist across reboot. A second sender needs the same session and
matching application file, not merely the receiver's name.

```text
ota targets
ota export 1
```

Copy the returned token to the other sender with `ota import TOKEN`. `ota save`
and `ota load` export/import the supported session file; local storage must be
available and not owned by USB. To receive a token through a private MeshCore
channel, use `ota listen CHANNEL_INDEX`, then `ota pending` and `ota accept` or
`ota reject`. Listening is temporary until reboot or `ota listen off`.
These are explicit import/accept operations, not automatic key broadcast.
Transfer tokens contain session authority: share only with intended operators.
`ota forget all` removes stored sessions. Cancelling a transfer retains them.

## Repeater, sensor and room management

Use the normal authenticated management CLI through a companion. `start loraota`
is available only in receiver builds with matching OTA integration. `rcli status`
is implemented in this tree's repeater and sensor CLI. Reliable CLI negotiation
also requires compatible, RCLI-enabled endpoints; a board name alone does not
prove the build flags enable it. Do not advertise `rcli status` as a universal
room/companion command.

Sensor integrations depend on build flags and detected hardware. XIAO S3 sensor
configuration includes Bosch autodetection/BME680 BSEC and INA detection flags;
BME/INA capabilities are not identical across every repeater/sensor environment.
Use `bme status` / `ina status` where that sensor build implements them.

The XIAO S3 expansion OLED uses the existing I2C bus. Its USER input is D1;
the Grove relay signal is A0/D0. See `variants/xiao_s3_wio` and
`src/helpers/XiaoGroveRelay.h` for board guards. Do not confuse GPIO0/BOOT with
the expansion USER button or connect the relay to the OLED control signal.

## Battery and boosted LTO systems

[Runtime battery management](runtime_battery_protection.md) applies to selected
nRF52 repeater/sensor builds. [INA3221 setup](ina3221_battery_protection.txt)
documents source/channel selection, persistent thresholds and CPU fallback.
`battery status` shows active settings; `battery config` shows saved settings.
E290 companion protection is separate and does not gain INA source selection
from the nRF52 patch. Room servers are outside that runtime battery integration.

## Maintainer release checklist

- Record upstream release/tag and fork source commit; build from a clean tag.
- List exact environments, dependency/tool versions and receiver/bootloader pairing.
- Separate application BINs, local-install images and bootloader DFU packages.
- Publish SHA-256 checksums and installation/recovery instructions.
- State which targets compiled and which passed hardware tests; document migrations.
- Preserve licenses and exclude credentials, live identities and session tokens.
- Review each new upstream release and document the integration status, consistent
  with the commitment in the repository README.
