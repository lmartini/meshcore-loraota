# MeshCore LoRa OTA

An independently maintained MeshCore fork for direct radio firmware updates, remote sensors, and battery-powered repeaters. Based on MeshCore v1.18.0, with custom companion senders and matching receiver integrations.

This branch was developed for the high Colorado mountain environment. We have difficult access to repeaters, and only for half the year. We also have significant solar panel shading, that causes high mountain repeaters to loose power. Meshcore does not have any battery management which resulted in dead repeaters that cannot recover from power failures. While most hardware has charging li-ion battery support I have not found any hardware that protects the battery when discharging. That is left for the software.

Maintained by Luca Martini. This project is independent of the upstream [MeshCore project](https://github.com/meshcore-dev/MeshCore).

## Upstream release commitment

**We will follow upstream MeshCore releases.** We will review each upstream release, bring applicable fixes and improvements into this fork, and work to carry the LoRa OTA, sensor and power-management features forward. Fork release notes will identify the upstream baseline, compatibility changes, and any remaining differences. Integration and testing may take time; a new upstream release does not mean an immediately available fork build.

The current published branch is `MeshCore-v1.18-loraota`. Its name identifies its baseline, not a commitment to remain on v1.18 indefinitely. Future baseline updates will be clearly identified in branches, tags and release notes.

## What this fork adds

- **Direct LoRa/GFSK application updates:** arm a receiver through its management CLI, then send firmware directly from a companion. Firmware data does not travel through the normal MeshCore mesh network.

- **Adaptive transfer speed:** robust LoRa discovery, faster LoRa transfer, optional GFSK 300 kbit/s, retransmission handling and link recovery.

- **Companion senders:** E290/E290 2W, Wio Tracker L1 Pro, T-Echo Card and ThinkNode M1 build profiles, with device-specific controls/storage/UI.

- **Saved update sessions:** retain recovery information across power loss; export/import sessions and explicitly accept session sharing over a private MeshCore channel.

- **Battery management:** configurable nRF52 repeater/sensor thresholds and recovery delays, plus INA3221 channel selection for batteries behind a boost converter. If the battery get too low, the CPU goes into low power mode and waits for the voltage to rise before reactivating the meshcore function. E290 companions have a separate battery-protection implementation.

- **Remote management and sensors:** reliable CLI support where enabled, sensor threshold/interval storage, environmental and current-monitor integrations, and XIAO S3 expansion OLED/Grove relay support.

Features are selected by build environment and hardware; they are not enabled on every device or every role. See the [fork guide](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/fork-guide.md).

## Start here

| Task | Documentation |
| - | - |
| Choose firmware, build, and use custom features | [Fork guide](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/fork-guide.md) |
| Update a receiver over direct radio | [LoRa OTA receiver guide](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/lora-ota.md) |
| Use E290 companion sender and configure Wi-Fi | [E290 companion guide](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/e290-companion-ota.md) |
| Configure repeater/sensor power protection | [Battery management](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/runtime_battery_protection.md) |
| Use an INA3221 with a boosted LTO battery | [INA3221 configuration and fallback](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/ina3221_battery_protection.txt) |
| Configure E290 companion power protection | [E290 battery guide](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/e290_companion_battery_protection.txt) |
| Wire the E290 external-amplifier radio | [E290 2W hardware](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/variants/heltec_e290_2w/README.txt) |
| Understand upstream protocols and ordinary commands | [Documentation index](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/docs/index.md) |


## Build

Clone this repository and select the fork branch or a release tag. Install PlatformIO in your preferred environment, then build the exact target, for example:

```
git clone --branch MeshCore-v1.18-loraota https://github.com/lmartini/meshcore-e290.git  
cd meshcore-e290  
pio run -e RAK\_4631\_repeater  
pio run -e Heltec\_E290\_companion\_ble\_wifi\_ota
```

Environment names and alternatives are listed in the fork guide. The companion sender build is different from the legacy E290 sensor-based dedicated sender. A stock upstream binary will not contain this fork's custom features.

## Firmware releases and bootloaders

Use this fork's [Releases](https://github.com/lmartini/meshcore-e290/releases) for compiled images when published. Each release should name the exact source tag, board, role, build environment, compatible receiver/bootloader revision, and installation method. Do not treat every environment present in the source as a hardware-tested release target.

The modified nRF52 LoRa OTA bootloader is a separate source project and release artifact. Install the matching board-specific bootloader before attempting an nRF52 LoRa update. Standard Adafruit bootloaders do not implement this custom radio protocol. Bootloader/SoftDevice DFU packages and application-only radio update files are different artifacts; use the release's installation instructions.

## Development and support

Report issues against this fork with the exact source tag/commit, board, build environment, bootloader version, logs and reproduction steps. Changes may be contributed directly here; upstream acceptance is not required to use this fork. Upstream fixes may also be proposed separately when appropriate.

Source review and host tests do not establish RF performance, USB behavior, e-paper timing or power-loss behavior on hardware. Release notes must distinguish build-tested and device-tested targets. Latest INA fallback changes have host test coverage; a full firmware build/hardware validation is still outstanding.

## License and attribution

MeshCore is distributed under the [MIT license](file:///net/slim/mnt/u1/local/systems/meshcore/src/MeshCore-git/license.txt). This fork retains that license and upstream copyright notices; custom contributions are published under MIT unless a file states otherwise. Dependencies, vendor components and binary libraries retain their own licenses. The separate bootloader tree must retain its Adafruit, Nordic and other component notices.

Thanks to Scott Powell and the MeshCore contributors, and the hardware/library projects on which this work depends.

