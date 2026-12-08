# MeshCore LoRa OTA

An independently maintained MeshCore fork for direct radio firmware updates,
remote sensors, and battery-powered repeaters. Based on MeshCore v1.19.0, with
custom companion senders and matching receiver integrations.

This branch was developed for the high Colorado mountain environment. We have
difficult access to repeaters, and only for half the year. We also have significant
solar panel shading, that causes high mountain repeaters to lose power.
Meshcore does not have any battery management which resulted in dead repeaters that
cannot recover from power failures. While most hardware has charging li-ion battery support
I have not found any hardware that protects the battery when discharging.
That is left for the software.

Maintained by Luca Martini. This project is independent of the upstream
[MeshCore project](https://github.com/meshcore-dev/MeshCore).

## Upstream release commitment

**We will follow upstream MeshCore releases.** We will review each upstream
release, bring applicable fixes and improvements into this fork, and work to
carry the LoRa OTA, sensor and power-management features forward. Fork release
notes will identify the upstream baseline, compatibility changes, and any
remaining differences. Integration and testing may take time; a new upstream
release does not mean an immediately available fork build.

The published development branch is `main`. This source integrates upstream
v1.19.0; see [integration notes](docs/upstream-v1.19-integration.md) for the
migration and validation status. The existing `meshcore-v1.18-loraota-2.7.2`
tag remains the v1.18-based release. New baseline builds must use a new tag;
existing release tags and binaries are not replaced.

## What this fork adds

- **Direct LoRa/GFSK application updates:** arm a receiver through its management
  CLI, then send firmware directly from a companion. Firmware data does not
  travel through the normal MeshCore mesh network.
- **Adaptive transfer speed:** robust LoRa discovery, faster LoRa transfer,
  optional GFSK 300 kbit/s, retransmission handling and link recovery.
- **Companion senders:** E290/E290 2W, Wio Tracker L1 Pro, T-Echo Card and
  ThinkNode M1 build profiles, with device-specific controls/storage/UI.
- **Saved update sessions:** retain recovery information across power loss;
  export/import sessions and explicitly accept session sharing over a private
  MeshCore channel.
- **Battery management:** configurable nRF52 repeater/sensor thresholds and
  recovery delays, plus INA3221 channel selection for batteries behind a boost
  converter. Missing INA falls back to CPU voltage without erasing configuration.
  ProMicro E22-M33S protection is disabled by default until enabled through the
  CLI; a missing INA warns and permits boot even when protection is enabled.
  E290 companions have a separate battery-protection implementation.
- **Acknowledged reboot:** repeaters and sensors reply with the request time in
  UTC, then reboot after a fixed five-second grace period even if the reply fails.
- **Remote management and sensors:** reliable CLI support where enabled, sensor
  threshold/interval storage, environmental and current-monitor integrations,
  and XIAO S3 expansion OLED/Grove relay support.

Features are selected by build environment and hardware; they are not enabled
on every device or every role. See the [fork guide](docs/fork-guide.md).

## Start here

| Task | Documentation |
| --- | --- |
| Choose firmware, build, and use custom features | [Fork guide](docs/fork-guide.md) |
| Build and publish firmware releases | [Release workflow](docs/firmware-releases.md) |
| Review v2.7.2 changes by file | [v2.7.2 release notes](docs/releases/meshcore-v1.18-loraota-2.7.2.md) |
| Check repeater INA/BME sensors | [Sensor diagnostics](docs/repeater-sensor-diagnostics.md) |
| Reboot a repeater or sensor | [CLI reboot behavior](docs/cli_reboot.txt) |
| Update a receiver over direct radio | [LoRa OTA receiver guide](docs/lora-ota.md) |
| Use E290 companion sender and configure Wi-Fi | [E290 companion guide](docs/e290-companion-ota.md) |
| Configure repeater/sensor power protection | [Battery management](docs/runtime_battery_protection.md) |
| Use an INA3221 with a boosted LTO battery | [INA3221 configuration and fallback](docs/ina3221_battery_protection.txt) |
| Configure E290 companion power protection | [E290 battery guide](docs/e290_companion_battery_protection.txt) |
| Wire the E290 external-amplifier radio | [E290 2W hardware](variants/heltec_e290_2w/README.txt) |
| Understand upstream protocols and ordinary commands | [Documentation index](docs/index.md) |

## Build

Clone this repository on `main`, or select a release tag. Install
PlatformIO in your preferred environment, then build the exact target, for example:

```sh
git clone https://github.com/lmartini/meshcore-loraota.git
cd meshcore-loraota
pio run -e RAK_4631_repeater
pio run -e Heltec_E290_companion_ble_wifi_ota
```

Environment names and alternatives are listed in the fork guide. The companion
sender build is different from the legacy E290 sensor-based dedicated sender.
A stock upstream binary will not contain this fork's custom features.

## Firmware releases and bootloaders

Use this fork's [Releases](https://github.com/lmartini/meshcore-loraota/releases)
for compiled images when published. Each release should name the exact source
tag, board, role, build environment, compatible receiver/bootloader revision,
and installation method. Do not treat every environment present in the source
as a hardware-tested release target.

The modified nRF52 LoRa OTA bootloader has a
[separate repository and releases](https://github.com/lmartini/meshcore-loraota-bootloader). Install the matching board-specific bootloader before attempting an
nRF52 LoRa update. Standard Adafruit bootloaders do not implement this custom
radio protocol. Bootloader/SoftDevice DFU packages and application-only radio
update files are different artifacts; use the release's installation instructions.

## Development and support

Report issues against this fork with the exact source tag/commit, board, build
environment, bootloader version, logs and reproduction steps. Changes may be
contributed directly here; upstream acceptance is not required to use this fork.
Upstream fixes may also be proposed separately when appropriate.

Source review and host tests do not establish RF performance, USB behavior,
e-paper timing or power-loss behavior on hardware. Release notes must distinguish
build-tested and device-tested targets. Latest INA fallback changes have host
test coverage; a full firmware build/hardware validation is still outstanding.

## License and attribution

MeshCore is distributed under the [MIT license](license.txt). This fork retains
that license and upstream copyright notices; custom contributions are published
under MIT unless a file states otherwise. Dependencies, vendor components and
binary libraries retain their own licenses. The separate bootloader tree must
retain its Adafruit, Nordic and other component notices.

Thanks to Scott Powell and the MeshCore contributors, and the hardware/library
projects on which this work depends.
