# Direct LoRa OTA receivers

This fork sends application firmware over a direct radio link. Normal MeshCore
is used to arm/manage a receiver; firmware bytes do not traverse the mesh.
For build selection and current speed policy see the [fork guide](fork-guide.md).

## nRF52 prerequisite

Install the matching board-specific LoRa OTA bootloader and build the paired
receiver application. The application checks the bootloader capability record
(board, ABI, flash layout and mailbox). A stock Adafruit bootloader is insufficient.
This source tree contains receiver integration, not a complete bootloader release.
Use the bootloader source/release matching your application and sender protocol.

Supported configured examples include RAK4631/RAK3401 repeater, sensor and room
builds, and XIAO nRF52 repeater/sensor. Check the actual variant INI and release
manifest for additional targets. ESP32 receiver integration is a separate path;
it does not use an Adafruit nRF52 bootloader or these flash addresses.

## Arm and transfer

```text
get bootloader.ver
start loraota 912.000 600
```

The nRF52 command accepts 863..928 MHz and 10..3600 seconds. Example reply:

```text
OK loraota 912.000000 600s; starts in 10s; key=<32 hex digits>
```

The application defers reboot so its management reply can be transmitted;
transmit completion participates in the grace-period timing. Save the complete
reply or let the companion capture the response to its tracked arm command.
Select the same frequency and saved session on the sender.

Use an application-only `.bin` built for the exact receiver board and layout.
An nRF52 PlatformIO DFU ZIP can contain the application binary; inspect/extract
that binary, not a bootloader or SoftDevice image. Do not rename a ZIP to BIN.
Do not send a merged ESP32 flash image to an nRF52 receiver.

## Recovery and transport compatibility

With the paired receiver bootloader, an unused arm window returns to the existing
healthy application. Once application data has overwritten flash, cancellation
cannot restore the old application. Keep the session for another transfer or use
the board's supported local recovery transport. A final transfer ACK indicates
image acceptance, not proof that the new application is functioning.

The old statement that BLE DFU was always removed is obsolete. This fork's
application can detect the paired bootloader's BLE DFU capability; availability
of `start ota` depends on that installed bootloader. USB/BLE bootloader upgrades
and LoRa application updates are different operations. Do not send a bootloader
DFU ZIP through the application-only LoRa path.

Current adaptive senders use robust SF7/BW250 discovery/recovery, faster LoRa,
and optional GFSK. Use receiver firmware implementing the matching configuration
commands and fallback timers. A historical fixed-BW500 receiver is not assumed
compatible with this sender. Verify the exact pair in release notes.

For this nRF52 integration the application starts at 0x26000, is limited to
0xD4000, and reserves the top 128 bytes of RAM for the mailbox. The new application's
trial-boot confirmation and watchdog paths are part of receiver integration;
retain them when changing startup code. See `src/helpers/nrf52/LoraOTA.*` and
its linker scripts rather than copying these addresses to another MCU family.

## Build

```sh
pio run -e RAK_4631_repeater
pio run -e RAK_3401_sensor
pio run -e Xiao_nrf52_repeater
```

This repository already contains the integrations. Historical patch-chain commands
are not installation instructions for a fresh clone of this fork. Build from the
intended release tag and follow that release's bootloader installation procedure.
