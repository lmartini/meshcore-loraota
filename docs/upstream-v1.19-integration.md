# MeshCore v1.19 integration

This integration merges upstream stable `repeater-v1.19.0` (commit
`a2921870ce519bc05db29e1a8aa6d717ba19624c`) into Luca's custom checkpoint
`f1911264` (`Merge development changes and correct ProMicro E22 battery protection`).
The companion, repeater and room-server v1.19.0 tags identify the same source
commit. The common ancestor is the v1.18.0 source commit `81dbae59`.

The merge retains both histories. It does not modify the separate bootloader
repository, the LP-1.6 protocol, existing release tags, or published binaries.

## Integration choices

- Preserve LoRa/GFSK OTA receivers and all companion senders, saved sessions,
  RCLI, the fixed five-second reboot acknowledgment, sensor thresholds and relay
  configuration, INA/BME diagnostics, and persisted battery protection settings.
- Move the custom E290/M1 companion display changes into upstream's shared
  `src/helpers/ui/companion-new` implementation. Keep the new meshpocket-specific
  UI independent. Use upstream's target-owned UI instances and new begin API,
  including the separate Wio OTA entrypoint.
- Move the E290 room's post/environment display to `src/helpers/ui/room-e290`.
  Other repeater/sensor/room builds use upstream's shared server UI. Preserve
  the XIAO S3 expansion display's presence check and relay support.
- Adapt companion OTA code and persistence tests to `CompanionNodePrefs.h`.
  Keep verified name/Wi-Fi/connection-mode saves behind `savePrefsVerified()`;
  upstream's void `savePrefs()` callback delegates to it.
- Preserve companion interface suspension during OTA. The e-paper busy hook
  services ordinary mesh activity but never recursively enters the OTA sender
  or its display refresh.
- Preserve the ThinkNode M1's e-paper image when putting its controller to sleep.
- Carry shared-rail and relay-pin protection into upstream's extracted RAK GPS
  driver: protected builds do not pulse WB_IO2 or use reserved WB_IO4 for probing.
  The explicit upstream `RAK_4631_repeater_gps_power` environment remains a
  separate opt-in environment that can cut its shared slot power rail.
- Keep ProMicro E22-M33S protection OFF by default, with persisted CLI opt-in.
  Missing/invalid INA warns and boots; valid low voltage with protection enabled
  still enters recovery. Other RAK/XIAO boards retain CPU-voltage fallback.
- Preserve upstream's telemetry permission checks before adding custom sensor
  telemetry. Retain upstream UTF-8 validation and reply-echo protection. Recognize the
  negotiated RCLI binary trailer separately from the UTF-8 text and zero padding;
  otherwise upstream validation silently discards reliable CLI replies.
- Do not introduce the upstream XIAO S3 indefinite wait for USB serial readiness;
  standalone repeater/sensor startup must work without a USB host.
- Firmware identification and repeater/sensor filenames now report v1.19.0.
  Custom feature suffixes remain v2.7.2 (receiver) and v3.6 (companion).
- Extend the build-check matrix to cover the custom OTA environments and E290
  room display, in addition to the existing upstream and ProMicro coverage.

## Validation

Native checks completed on the merged source:

- 93 active upstream tests: empty contact slots, mesh tables, UTF-8 helpers,
  configuration serializer, hex utilities, routing policy and KISS modem controls. The upstream
  companion preference test is currently disabled upstream; the fork's separate
  persistence suite tests actual preference round-trips in three transport modes.
- Four new RCLI packet regression cases (eight tests with the contact-slot
  cases): negotiated replies and ACKs, duplicate suppression, stale nonces,
  invalid text/trailers/padding, legacy replies, and ordinary chat validation.
  Reproduce with `pio test -e native_rcli`.
- Battery guard: CPU recovery, USB bypass, wake timing, flash persistence,
  ProMicro opt-in, missing/invalid INA, and valid-low external battery recovery.
- Radio startup retry, 12 reboot scenarios, and E290 battery logic/adapter tests.
- Wi-Fi/BLE/dual-mode preference persistence, including failed/stale flash saves.
- Paired bootloader/sender protocol tests, session handoff parsing, lost/corrupt
  ACKs, flash faults, reset recovery, image checks and ESP32 OTA controller tests.
- Eleven release-tool tests and the ProMicro external-amplifier power guard tests.

Address/undefined-behavior sanitizer tests use `ASAN_OPTIONS=detect_leaks=0`
because leak scanning is unavailable under the execution environment's tracing.
These tests use hardware mocks; they do not establish RF or physical-device
behavior.

All 13 firmware targets listed in the fork's Makefile built successfully with
PlatformIO. Two additional environments also built: `ProMicro_E22_900M33S_repeater`
and `Heltec_E290_room_server`. The bundle's `VALIDATION.txt` records per-target
flash usage. No hardware was flashed or tested.

## Install and promote

Import the supplied Git bundle into a clean `MeshCore-git` checkout containing
`f1911264`. Use a separate worktree to build the integration; do not copy files
over either existing tree or repeat the upstream merge after importing it.
The bundle contains the resolved merge and its upstream ancestry.

After the target builds and device checks pass, fast-forward `main` to the
integration branch and push `personal main`. Keep the existing v1.18 release
unchanged. A future v1.19 firmware publication needs a new release tag and its
own release notes; no release is created by importing this bundle.
