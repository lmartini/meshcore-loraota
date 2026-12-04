## Changes in v2.7.2

RAK3401 and SenseCAP Solar repeaters now use the same INA3221/INA219
identification path as the RAK4631, XIAO nRF52 and XIAO S3 WIO release repeaters.
INA3221 manufacturer/die IDs are checked before the INA219 fallback, and
telemetry channels CH2-CH4 remain reserved when the monitor is absent.

The shared CLI now supports `ina status` and `bme status` for environment sensor
backends. INA status reports startup detection and available channels. BME status
reads Bosch chip IDs at 0x76 and 0x77 on the configured sensor bus. Existing sensor
application diagnostic handlers remain unchanged.

XIAO nRF52 repeater builds disable the Adafruit BME680 driver when selecting
Bosch BSEC, preventing the Adafruit driver from claiming the device first.

Wio Tracker L1 Pro OTA display lines are clipped to the OLED width. Long target
names no longer wrap over the modulation/coding status. The filename viewport
and discovery list also stay within their available width; stored names and
file selection remain intact.

### Upgrade notes

- RAK3401 and SenseCAP Solar repeater INA3221 defaults change from 0x42 to 0x40.
  If your monitor is strapped to 0x42, override TELEM_INA3221_ADDRESS before
  compiling. Saved battery.source address/channel settings are unchanged.
- INA status is startup state, not hot-plug monitoring. Reboot after changing
  attached sensors. BME chip IDs show bus presence, not driver health.
- No new BMA or AHT30 driver is included.
- No bootloader update is required specifically for these changes.

### Versions and assets

- Release tag: `meshcore-v1.18-loraota-2.7.2`.
- Default repeater/sensor version and asset labels: `v1.18.0-LoraOTA-v2.7.2`.
- RAK4631 Sensor IO override: `v1.18.0-RAK4631-Sensor-IO-v2.7.2`.
- Companion version strings/filenames remain v3.6. The release tag and manifest
  commit distinguish this Wio UI fix from earlier companion v3.6 binaries.
- The existing Makefile selection remains 13 environments and 18 firmware
  assets, including five BINs extracted from nRF52 application DFU ZIPs.
- This release contains application firmware only, not bootloader images.

### File-by-file changes since v2.7.1

| File | Description |
| --- | --- |
| `Makefile` | Set repeater/sensor asset version to v2.7.2 and remove the -RLY marker; retain companion v3.6 and all existing build targets. |
| `README.md` | Identify v2.7.2 and link release notes and repeater diagnostics. |
| `RELEASE.md` | Update release build, tag and publish commands to v2.7.2. |
| `docs/firmware-releases.md` | Update examples and stage the build before creating/pushing its tag. |
| `docs/releases/meshcore-v1.18-loraota-2.7.2.md` | Describe this release, per-file changes and upgrade considerations. |
| `docs/repeater-sensor-diagnostics.md` | Document identification, diagnostic commands, address defaults and limitations. |
| `examples/companion_radio/wio_l1_ota/App.cpp` | Clip OLED text before drawing, preserve filename scrolling, and reserve discovery RSSI space. |
| `examples/simple_repeater/MyMesh.h` | Set the default embedded repeater version to v2.7.2 without the -RLY marker. |
| `examples/simple_sensor/SensorMesh.h` | Match the v2.7.2 repeater/sensor version format without the -RLY marker. |
| `src/helpers/CommonCLI.cpp` | Dispatch ina status and bme status through the active sensor backend. |
| `src/helpers/SensorManager.h` | Add an optional read-only diagnostic interface with a default unsupported result. |
| `src/helpers/sensors/EnvironmentSensorManager.h` | Declare the environment diagnostic implementation. |
| `src/helpers/sensors/EnvironmentSensorManager.cpp` | Report initialized INA channels and read Bosch IDs without reinitializing sensors. |
| `variants/rak3401/platformio.ini` | Enable INA identification at 0x40 and three-channel telemetry for the repeater. |
| `variants/rak4631/platformio.ini` | Update the Sensor IO embedded version override to v2.7.2. |
| `variants/sensecap_solar/platformio.ini` | Enable INA identification at 0x40 for the base repeater and inherited LoRa OTA repeater. |
| `variants/xiao_nrf52/platformio.ini` | Disable the competing Adafruit BME680 driver in the BSEC repeater build. |

### Validation

Source/configuration checks and native diagnostic checks cover the changes.
The local release-build must compile every selected environment successfully
before publication. Its manifest records the actual source commit and asset
checksums. Compilation alone does not establish hardware validation.
