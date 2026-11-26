# E290 Wi-Fi companion with LoRa OTA sender — revision 2

Normal operation is the MeshCore v1.18.0 Wi-Fi/IP companion. The same running
application can temporarily lend its SX1262 to the LoRa firmware sender. Wi-Fi
and the local CLI remain available; mesh radio traffic is paused during sender
mode and restored on exit. There is no reboot when changing modes.

## Apply and build

The revision-2 bundle contains incremental diffs:

- `0004-e290-wifi-companion-ota-v2.patch`: apply to your MeshCore tree **after**
  `0003-e290-lora-ota-sender-custom-v1.18.0.patch` from the preserved sender bundle.
- `0005-bootloader-ota-discovery-v2.patch`: apply to the bootloader tree **after**
  the original `0001-bootloader-lora-ota.patch`.

Do not reapply the original patches if already installed. Existing custom
sensor code and older build environments are retained. There is no new receiver
MeshCore application patch: keep the already patched application and its
`start loraota` command.

In the MeshCore checkout:

```sh
git apply --check /path/to/0004-e290-wifi-companion-ota-v2.patch
git apply /path/to/0004-e290-wifi-companion-ota-v2.patch
pio run -e Heltec_E290_companion_wifi_ota
pio run -e Heltec_E290_companion_wifi_ota -t upload
```

For an 8 MB E290, replace the environment with
`Heltec_E290_companion_wifi_ota_8MB`. Use the environment matching the actual
flash capacity. `-t mergebin` is also supported.

**Install this revision by full USB upload.** It changes the partition table to
separate companion storage from uploaded firmware. App-only Wi-Fi OTA does not
install the new partition table. Back up firmware files from the old USB volume
first, then use Format storage in the new sender menu and copy the files back.
Configure the new companion's identity/settings as needed; the previous sensor
or sender's filesystem is not migrated.

Partition layout: app 0x10000..0x300000 (3008 KiB); FAT firmware volume at
0x300000 (12 MiB on 16 MB boards, 4 MiB on 8 MB boards); separate 1 MiB SPIFFS
at the end of flash for companion identity, contacts and preferences. Usable
FAT capacity is slightly smaller because wear levelling uses some space.
OTA session keys are kept in a separate NVS namespace, never in the USB volume.

In the bootloader checkout:

```sh
git apply --check /path/to/0005-bootloader-ota-discovery-v2.patch
git apply /path/to/0005-bootloader-ota-discovery-v2.patch
make BOARD=wiscore_rak4631_board LORA_OTA=1 DEBUG=0 clean
make -j4 BOARD=wiscore_rak4631_board LORA_OTA=1 DEBUG=0 all
make BOARD=wiscore_rak3401 LORA_OTA=1 DEBUG=0 clean
make -j4 BOARD=wiscore_rak3401 LORA_OTA=1 DEBUG=0 all
```

Use your established bootloader installation procedure. If installing its DFU
ZIP invalidates the application, reinstall the existing LoRa-capable application;
there is no new application ABI or application source change for discovery.
RAK3401 requires the previously supported RAK13302 radio hardware.

## Configure Wi-Fi

USB CDC is a plain text CLI at 115200 baud in this build. It accepts CR or LF.
The companion's Wi-Fi socket retains the ordinary framed MeshCore protocol on
TCP port 5000; it is not a Telnet shell. Use a trusted local Wi-Fi network.

Enter the following separately through USB serial:

```text
set wifi.ssid YOUR_SSID
set wifi.pwd YOUR_PASSWORD
set wifi.enabled 1
reboot
```

The companion screen shows its IP address. Set the normal mesh radio parameters
and contact list through your MeshCore client, just as for other IP companions.
USB CDC remains a CLI, not a second binary companion transport.

## Transfer workflow

1. Hold the E290's **USER (GPIO21)** for two seconds to open the sender, or select
   its **LoRa OTA sender** companion screen. BOOT is GPIO0; RESET is separate.
2. On first installation choose Format storage and hold USER for two seconds.
   Choose USB file transfer, copy paired application-only RAK `.bin` images to
   the drive, and safely eject it. Return to companion mode before arming a RAK.
   The existing `tools/prepare_lora_sender.py --image` helper can extract a
   PlatformIO ZIP; its `--session` option is not used by this companion build.
3. Connect your MeshCore client to **this E290** over IP. Open the target RAK's
   administrator management CLI, authenticate as usual, then send, for example:

   ```text
   start loraota 912.000 600
   ```

4. The E290 observes the outgoing command and automatically captures its matching
   management reply: target contact, frequency and session key. There is no
   manual key copying. `ota status` and `ota targets` report saved sessions.
5. Enter sender mode with the USER-button shortcut, the companion screen, or
   local CLI `ota sender`. It uses the last captured frequency. It waits for
   in-flight and queued mesh transmissions to finish, up to 30 seconds.
6. Choose **Find receivers**. After the RAK's ten-second transition and its
   next beacon, the display lists its board, short session ID and captured
   contact name. Select it, select the correct image, then hold USER for two
   seconds to send. Entries without a captured key show **NO KEY** and cannot
   be used to send firmware.
7. After the result, select **Return to companion**, or issue `ota companion`.
   The normal mesh frequency, bandwidth, spreading factor, coding rate, power
   and receive-gain settings are restored. Check the RAK's health afterward;
   final OTA acceptance does not prove the new application has started.

Preload firmware before arming the receiver so file copying does not consume
its idle timeout. If an old receiver bootloader has no discovery support, or
if a prior transfer already passed BEGIN, use **Saved sessions** to select the
captured target directly. The receiver still authenticates and checks the board
before any application data is written.

Each new successful arm reply replaces that contact's saved session. Up to eight
contacts can be saved. Failed/cancelled transfers retain their keys across E290
restarts for recovery. `ota forget all` explicitly removes saved sessions.
An interrupted receiver update has no rollback; restart the upload from byte zero
with the retained session, or recover using USB. Leaving E290 sender mode does not
repair an incomplete RAK image.

## Buttons and local CLI

In sender mode, BOOT short advances, USER short selects, and BOOT hold returns
from a list. USER hold confirms sending/formatting, or cancels a transfer.
Choose Frequency to edit MHz: BOOT increments the current digit, USER advances
between nine digits, USER hold saves, BOOT hold cancels. Range: 863–928 MHz.
This sets the discovery listening frequency. Selecting a saved target restores
that target's captured frequency; it never silently changes the target's channel.

| Local companion CLI command | Action |
|---|---|
| `ota sender` | Enter sender at the last selected/captured frequency |
| `ota sender 912.000` | Enter sender and listen at this frequency |
| `ota freq 912.000` | Set discovery frequency |
| `ota status` | Show mode, sessions, transfer counters and storage state |
| `ota targets` | List saved contact names and indexes, never keys |
| `ota target 1` | Select saved target 1 and show firmware list; sender mode required |
| `ota cancel` | Cancel the active upload; retain recovery session |
| `ota companion` | Restore normal companion mode; first cancel/eject if busy |
| `ota forget all` | Remove all stored OTA sessions |

The local CLI is accessible through v1.18's existing run-CLI command over IP,
through USB text serial, or using this stdlib-only helper:

```sh
python3 tools/e290_ota_cli.py 192.168.1.50 ota status
python3 tools/e290_ota_cli.py 192.168.1.50 ota sender
python3 tools/e290_ota_cli.py 192.168.1.50 ota companion
```

The normal companion supports one TCP client: disconnect your MeshCore client
before using this helper. Ordinary transmit and configuration commands return
busy while the radio is in OTA mode. Local OTA status/cancel/exit remain available.

## Discovery and authentication

Capture requires a pending outgoing `start loraota` command to the same full
contact public key, matching CLI prefix, frequency and timeout. Unsolicited,
malformed, duplicate or more-than-120-second-old replies are not captured.
Sessions come from the existing encrypted management conversation; no session
key is broadcast. The E290 does not silently obtain keys from other companions.

The bootloader advertises a 40-byte beacon every 2–3 seconds while waiting for
BEGIN. It stops advertising once BEGIN is accepted. Beacons do not extend the
idle timeout, write flash or change recovery/commit behavior. Discovery works
only on the selected OTA frequency with SF5, BW500, CR4/5, private sync 0x12,
12-symbol preamble and the existing OTA PHY settings.

| Byte offset | Contents |
|---|---|
| 0..3 | `LO`, ABI 1, type 0x81 |
| 4..7 | Board ID, little-endian (3401 or 4631) |
| 8..11 | Frequency in Hz, little-endian |
| 12..19 | First 8 bytes of HMAC-SHA256(key, ASCII `MeshCoreLoRaOTA.discovery`) |
| 20 | Recovery flag: 0 normal arm, 1 recovery |
| 21..23 | Reserved zero bytes |
| 24..39 | First 16 bytes of HMAC-SHA256(key, bytes 0..23) |

The session ID changes when the target generates a new key. A matching HMAC
binds a discovered board to a saved session. Unknown IDs are displayed as
unverified and cannot authorize a transfer. Discovery is advisory: the existing
authenticated BEGIN/DATA/END exchange and image validation remain decisive.

## Validation

Host tests cover reply parsing and binding, replay/timeout/wrap cases, real C
receiver discovery interoperability, both board IDs, frame tampering, fragmented
TCP replies, and the original sender/receiver/flash-state tests. See the bundle's
VALIDATION.txt for exact firmware build results and memory usage.

Physical E290 USB, Wi-Fi, e-paper and radio-handoff tests, and real RAK OTA tests,
remain required. Start with a nearby receiver that can be recovered by USB.
