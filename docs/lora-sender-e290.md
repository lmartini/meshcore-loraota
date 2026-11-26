# E290 direct LoRa OTA sender

Patch baseline: your uploaded custom `examples/simple_sensor/main.cpp` and
`variants/heltec_e290/platformio.ini`, originally based on MeshCore **v1.18.0**
(`81dbae592ffad40b4212bc0b37e82b38da08f4bc`). This replaces the stock-tree patch;
do not apply both. Your existing main.cpp content is preserved byte-for-byte
inside the ordinary sensor branch, and your E290 configuration is preserved
with the two sender environments appended. The INI file retains mode 100755.

This adds a dedicated transmitter mode to `examples/simple_sensor/main.cpp`.
The ordinary sensor implementation remains under the other preprocessor branch.
All sender implementation files are guarded by the dedicated build flag, so
existing sensor builds can continue to compile their directory recursively.
The dedicated build uses the existing E290 display driver and pinned RadioLib;
it does not run a room server, sensor mesh, Wi-Fi, or BLE service.

Requires the previously supplied **LoRa OTA ABI 1 bootloader and application
patches** on the destination RAK4631 or RAK3401 + RAK13302. Stock MeshCore binaries
and stock BLE OTA bootloaders are not compatible with this raw-radio protocol.
No receiver patch changes are required for this sender.

## Build and install

For an existing custom checkout, start with the `git apply --check` command.
The clone/switch commands below are for a fresh checkout of your saved tag.

```sh
git clone https://github.com/lmartini/meshcore-e290.git
cd meshcore-e290
git switch -c e290-lora-ota v1.18-custom-1
git apply --check /path/to/0003-e290-lora-ota-sender-custom-v1.18.0.patch
git apply /path/to/0003-e290-lora-ota-sender-custom-v1.18.0.patch
python3 -m pip install platformio
pio run -e Heltec_E290_lora_ota_sender
pio run -e Heltec_E290_lora_ota_sender -t upload
```

Use the E290 **HF/SX1262** variant for the 863–928 MHz receiver protocol. The main
environment targets the 16 MB flash board. For an 8 MB flash unit, substitute
`Heltec_E290_lora_ota_sender_8MB` in every command. Both use the existing E290
PSRAM configuration. Runtime checks reject a storage partition extending beyond
the detected flash capacity.

This uses a new partition layout: one factory application slot at `0x10000`,
ending at `0x300000`; the remaining **13 MiB** (16 MB build) or **5 MiB** (8 MB
build) is allocated to firmware storage. Wear levelling and FAT metadata reduce
usable space. It is a dedicated sender installation; previous MeshCore storage
is not retained by this layout. Install the full PlatformIO image set, including
the partition table, rather than replacing only the old application's binary.

For a merged image for another USB flashing tool:

```sh
pio run -e Heltec_E290_lora_ota_sender -t mergebin
```

Flash `.pio/build/Heltec_E290_lora_ota_sender/firmware-merged.bin` at **0x0**.
A local USB download-mode recovery remains available: hold BOOT, tap RESET,
release BOOT, then flash. Do not hold BOOT while resetting for ordinary startup.
The E290's own ESP32 image is never accepted as a target RAK update file.

## Buttons and display

| Screen | BOOT / GPIO0 | USER / GPIO21 |
|---|---|---|
| Main menu | Next item | Select |
| File list | Next file; hold 2 s to go back | Select and validate file |
| Send confirmation | Back | Hold 2 s to start |
| Transfer | No action | Hold 2 s to cancel |
| Format confirmation | Cancel | Hold 2 s to format storage |
| Result/session information | Back | Back |
| USB mode | No action | After unplugging, hold 2 s to reclaim storage |

RESET remains a hardware reset button. Inputs are debounced and a button held at
startup must be released before it can activate a menu item. Files are sorted;
up to 32 root-directory `.bin` files with filenames under 96 bytes are listed.
The e-paper shows selected file, board, size, frequency, progress, retry count,
elapsed time, and completion/error status. Refreshes occur between packet ACKs,
not while an ACK is expected.

## First use and normal workflow

1. On first boot, choose **Format storage**, then hold USER for two seconds.
   Formatting is explicit; a damaged or unrecognised filesystem is never
   automatically erased.
2. Choose **USB file transfer** and connect the E290 to a computer. It appears as
   a regular FAT mass-storage volume and a USB CDC serial port. The OS may show
   an unnamed volume; you can label it normally. Files remain in flash after
   power is removed.
3. Copy one or more paired, application-only RAK `.bin` files to the root. For a
   MeshCore PlatformIO DFU ZIP, extract its `firmware.bin`; do not copy UF2, HEX,
   combined bootloader/SoftDevice images, or the ZIP itself into the file menu.
4. Start the target's existing administrator CLI command, for example
   `start loraota 912.000 600`. Save its reply containing the new session key.
5. Put this single line in `SESSION.TXT`, substituting the returned key:
   `session 912.000 <32 hexadecimal key digits>`
6. **Safely eject** the USB volume in the computer's OS. The E290 remounts the
   files locally and returns to its menu. A plain filesystem unmount may not send
   the device an eject command; in that case unplug after unmounting and hold
   USER to return. Do not unplug during writes.
7. Choose **Send firmware**, select a file, check its board/frequency/key suffix,
   and hold USER to send. The target's idle window must still be open.

Preload large firmware files before starting the target's idle timer. The
included helper can validate/copy a BIN or extract a PlatformIO ZIP:

```sh
python3 tools/prepare_lora_sender.py /path/to/USB-drive --image /path/to/firmware.zip --name RAK4631_REPEATER.bin
python3 tools/prepare_lora_sender.py /path/to/USB-drive --session
```

The second command prompts for the complete CLI reply without echoing the key.
Use `--replace` explicitly to replace a firmware file. These commands work in
tcsh as written. Manual file copying and editing `SESSION.TXT` also work.

Alternatively, while the volume is locally mounted and no transfer is active,
use a USB serial terminal (115200) to send:

```text
session 912.000 <32 hexadecimal key digits>
```

The sender saves the session in flash. Other serial commands are `status`,
`cancel`, and `usb`. Keys are not echoed in serial output or printed in full on
the screen, but **SESSION.TXT is plaintext on the USB volume**. Retain that key
for recovery, and replace it with the next target's newly returned key for a new
session. Authentication identifies the armed receiver; the firmware file's
marker selects the board type. There is no mesh address selection or discovery.

## Transfer and storage behaviour

Radio settings match the receiver: SF5, BW500 kHz, CR4/5, private sync `0x12`,
12-symbol preamble, explicit header, CRC, normal IQ, LDRO off, 1.8 V TCXO, DIO2 RF
switch, and 22 dBm configured SX1262 output. Frequency comes from the session.
Transfer uses 224-byte data blocks, stop-and-wait ACKs, one-second ACK timeout,
and at most ten attempts per packet. Every frame has the receiver's 16-byte
HMAC-SHA256 tag. File inspection checks size, vectors, board/ABI marker, and
computes the entire SHA-256 before BEGIN.

The ACK turnaround polls TX_DONE promptly before arming RX. E-paper and serial
session writes are excluded from the ACK-critical section. Firmware streams
from flash; a complete image does not need to fit in RAM.

USB and the application have exclusive filesystem ownership. On USB entry all
local files are closed and FatFs is unmounted. The MSC interface exposes only
the wear-levelled `otastore` partition, with 512-byte logical sectors. Bounds
checks and read-modify-write preserve neighbouring bytes in a flash erase unit.
Writes complete synchronously; SCSI cache-sync is acknowledged accordingly.
After host eject, USB reports no medium before the local filesystem is mounted.
This is not a power-failure-proof filesystem: interrupted USB copying can require
recopying files, checking the disk, or formatting it again.

After the receiver accepts the first DATA, stopping transmission cannot restore
the old application. Cancellation, timeout, or sender power loss requires a full
retry from byte zero with the saved key or USB recovery at the receiver. Each
retry creates a new transfer ID. A successful final ACK means **the receiver
verified and committed the image**; target startup/health must still be checked.

## Validation

```sh
python3 tests/lora_sender/run.py
python3 tests/lora_sender/run.py --bootloader /path/to/paired/patched/bootloader
```

The portable tests cover session/image validation, block bounds and partial
sector writes, injected storage failures, button hold/debounce/timer wrap,
Python HMAC/SHA-256 oracles, and the preparation helper. The optional integration
test runs the actual paired C bootloader receiver against this C++ sender for
both boards, maximum-size images, lost/corrupt ACKs, rejection paths, timeout
wrap, and cancelled-transfer restart. The bundle's validation report records
build results and exact image sizes.

**Hardware validation remains outstanding.** Before field use, test USB copy,
readback and eject on your OS; buttons and e-paper; a short no-sender idle timeout;
a complete RF transfer to each target board; lost/interrupted transfers; receiver
USB recovery; and the target's first-boot confirmation. Native tests do not
emulate USB enumeration, physical flash power cuts, RF timing or e-paper timing.

Hardware/API references: [Heltec schematic](https://resource.heltec.cn/download/HT-VME290/HT-VME290%20Schematic_Diagram.pdf),
[Arduino-ESP32 USB MSC API](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/usb_msc.html).
Implementation is compiled against the upstream MeshCore-pinned ESP32 platform
6.11.0 / Arduino-ESP32 2.0.17, not the latest Arduino API.
