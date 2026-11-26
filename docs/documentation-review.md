# Documentation review — 2026-11-26

Reviewed against the latest assembled source available for this fork: the supplied
v1.18 custom tree, XIAO S3 sensor fixes, and INA3221 CPU-fallback update. The two
uploaded battery files were previously verified byte-for-byte against that update.
This is not a live comparison with the maintainer's newly pushed GitHub branch.

## Corrections made

- Replaced the upstream-only README with fork scope, build selection, licensing,
  release instructions and an explicit commitment to follow upstream releases.
- Replaced historical patch-chain installation instructions with build/tag guidance.
- Removed the obsolete blanket statement that BLE DFU was removed from receivers;
  availability is determined by the installed paired bootloader's capabilities.
- Corrected E290 sender-mode BLE/IP suspension and documented the nRF CLI sender
  exception that keeps BLE for local control.
- Replaced fixed-BW500 protocol claims with the current shared adaptive policy:
  5 retry events down, 20 clean ACKs up within LoRa, 50 to enter/re-enter GFSK,
  12s link recovery and 120s no-firmware-progress deadline.
- Added session persistence/handoff and explicit import/accept behavior.
- Documented INA absence fallback, effective versus saved battery settings,
  deferred XIAO startup gate, and the limits of boosted-voltage protection.
- Distinguished `rcli status` in repeater/sensor from other role capabilities.
- Marked the sensor-based E290 sender as legacy instead of treating it as the
  current companion implementation.

## Source checkpoints

- `examples/simple_sensor/lora_sender/Protocol.cpp` and `.h`: shared transfer policy.
- `examples/companion_radio/main.cpp`: interface suspension and CLI sender exception.
- `examples/companion_radio/{lora_ota,wio_l1_ota,cli_ota}`: commands/UI/session handling.
- `src/helpers/nrf52/LoraOTA.cpp`: arming, capability checks and reply timing.
- `src/helpers/RuntimeBatteryGuard.h`, `RadioStartup.h`, `INA3221Battery.h`:
  persistence, voltage-source selection, fallback and radio startup.
- `examples/simple_repeater/MyMesh.cpp`, `examples/simple_sensor/SensorMesh.cpp`:
  role-specific reliable CLI status.
- `variants/*/platformio.ini`: documented environment names.
- `license.txt`: retained MIT project license.

## Limits and release checks still needed

No firmware/source behavior is changed by this documentation update. No complete
hardware matrix or bootloader binary inventory was available. Exact bootloader
package filenames, installed revisions, RF performance and device validation must
be recorded per release; this review does not certify those artifacts.

The base packet/protocol reference documents were indexed and retained, not
exhaustively audited against every upstream command/field. Separate older DOCX
user guides and documents outside this repository are not updated by this patch.
Use this README/fork-guide set as the current entry point. Do not publish old
patch bundles as current release installation instructions.

Before publishing, verify the repository URL in README if the personal repository
was renamed; verify the upstream base tag recorded for the release; and list
hardware-tested versus build-only targets and dependency licenses. Preserve the
upstream license and per-component notices.
