## Changes in v2.7.1

Repeaters and sensors acknowledge `reboot` and `clkreboot` with the device's
UTC request time, then reboot after a fixed five-second grace period. Reboot
is unconditional even if the reply cannot be delivered; duplicate requests
cannot extend the deadline. A transmission still active at the deadline may
be interrupted. Clock changes do not alter the millis-based deadline.

RCLI is enabled for the Generic E22 and SenseCAP Solar variant configurations.
README and release instructions now use the fork repository and `main` branch.

### Versions and assets

- Source baseline: MeshCore v1.18.0, with the existing custom fork changes.
- Release tag: `meshcore-v1.18-loraota-2.7.1`.
- Repeater/sensor asset labels and default embedded versions: v2.7.1.
- RAK4631 Sensor IO embedded version: `v1.18.0-RAK4631-Sensor-IO-v2.7.1`.
- Companion version labels remain v3.6; this update does not change companion code.
- The Makefile still builds 13 environments and stages 18 firmware assets,
  including five application BINs extracted from nRF52 DFU ZIPs.
- Generic E22 gains RCLI in source but is not in that default Makefile selection.
- These are application images; no bootloader update is included or required
  specifically for the reboot-acknowledgment change.

### File-by-file changes

| File | Description |
| --- | --- |
| `Makefile` | Label repeater and sensor release assets v2.7.1; retain companion v3.6 filenames and the existing target selection. |
| `README.md` | Document acknowledged reboot, retain the mountain-deployment context and upstream-release commitment, and correct repository, main-branch, build and release links. |
| `RELEASE.md` | Replace the upstream-only release instructions with the fork's local build, tag and publish procedure. |
| `docs/cli_reboot.txt` | Document the fixed five-second reboot policy, UTC timestamp, duplicate handling and local/remote CLI behavior. |
| `docs/firmware-releases.md` | Update main-branch and v2.7.1 examples, correct the count to 18 assets, and document inclusion of committed release notes. |
| `docs/releases/meshcore-v1.18-loraota-2.7.1.md` | Record this release's behavior, per-file descriptions, version conventions and validation limits. |
| `examples/simple_repeater/MyMesh.cpp` | Acknowledge reboot/clkreboot and service the unconditional five-second reboot deadline in the repeater loop. |
| `examples/simple_repeater/MyMesh.h` | Add reboot scheduler state and set the default embedded repeater version to v2.7.1. |
| `examples/simple_sensor/SensorMesh.cpp` | Acknowledge reboot/clkreboot and service the unconditional five-second reboot deadline in the sensor loop. |
| `examples/simple_sensor/SensorMesh.h` | Add reboot scheduler state and set the default embedded sensor version to v2.7.1. |
| `src/helpers/CLIReboot.h` | Implement shared fixed-delay reboot scheduling, UTC reply formatting, administrator checks and duplicate requests without deadline extension. |
| `tests/cli_reboot/run.sh` | Build and run the native reboot tests with address and undefined-behavior sanitizers. |
| `tests/cli_reboot/stubs/RTClib.h` | Provide the host DateTime API substitute used to test UTC reply formatting. |
| `tests/cli_reboot/test.cpp` | Cover 12 reboot scenarios including timing, duplicates, permissions, clock-reset requests and millis wraparound. |
| `tests/firmware_release/test_release.py` | Add coverage for committed release prose in published notes and rejection of ignored, uncommitted notes. |
| `tools/firmware_release.py` | Append tag-specific release descriptions from the exact source commit before generating checksums and publishing. |
| `variants/generic-e22/platformio.ini` | Enable RCLI in the shared Generic E22 build configuration. |
| `variants/rak4631/platformio.ini` | Update the RAK4631 Sensor IO embedded version override to v1.18.0-RAK4631-Sensor-IO-v2.7.1. |
| `variants/sensecap_solar/platformio.ini` | Enable RCLI in the shared SenseCAP Solar build configuration. |

### Validation

The uploaded source patch applied cleanly to published commit
`04b28b67389df0a50522ace012ce962802dace54`. Twelve native reboot scenarios and
eleven offline release-workflow tests passed. The release command was checked
for 13 unique environments and 18 output assets, and PlatformIO configuration
was parsed to verify the version override and RCLI flags.

These checks are not full firmware compilation or hardware validation. The
local `release-build` must complete successfully before publication; its
manifest identifies the actual source commit and generated firmware checksums.
