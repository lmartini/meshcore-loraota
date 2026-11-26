# Direct LoRa OTA integration (RAK4631 / RAK3401)

Source baseline: MeshCore v1.18.0, commit
`81dbae592ffad40b4212bc0b37e82b38da08f4bc`.
Requires the paired OTAFIX 2.3 LoRa bootloader patch. This is an engineering preview
requiring board testing; see the bootloader's `docs/LORA_OTA.md` for protocol,
recovery, and bench acceptance details.

Enabled environments:

* `RAK_4631_repeater`, `RAK_4631_room_server`, `RAK_4631_sensor`
* `RAK_3401_repeater`, `RAK_3401_room_server`, `RAK_3401_sensor`

Companion, Ethernet, bridge, and other environments are not enabled automatically.
To adapt one, its build must include `MESHCORE_LORA_OTA=1`,
`helpers/nrf52/LoraOTA.cpp`, and the new linker script; it must call
`board.onBootComplete()` only after successful setup, `board.loop()` regularly,
and preserve the board's transmit callbacks. This patch uses CC310's hardware TRNG
through `USE_CC310_HW_CRYPTO`, already enabled in the stock nRF52 base configuration.

```sh
git clone https://github.com/meshcore-dev/MeshCore.git
cd MeshCore
git checkout 81dbae592ffad40b4212bc0b37e82b38da08f4bc
git apply --check /path/to/0002-meshcore-v1.18.0-lora-ota.patch
git apply /path/to/0002-meshcore-v1.18.0-lora-ota.patch
python3 -m pip install platformio
pio run -e RAK_4631_repeater
pio run -e RAK_3401_repeater
```

PlatformIO packages the application binary inside `firmware.zip`. Extract it for
the LoRa sender (substitute your selected environment):

```sh
unzip -p .pio/build/RAK_4631_repeater/firmware.zip firmware.bin > firmware.bin
python3 /path/to/bootloader/tools/lora_ota.py firmware.bin --board 4631
```

For a local USB application install, the existing UF2 target remains available:
`pio run -e RAK_4631_repeater -t create_uf2`.

The application image starts at `0x26000` as before. The new linker script limits
its end to `0xD4000` (696 KiB, preserving ExtraFS) and reserves the highest 128 bytes
of RAM for the reboot mailbox. Existing filesystems and identities do not move.

The CLI addition uses `MainBoard::handleCommand`, which CommonCLI already calls;
`CommonCLI.cpp/.h` and `MeshCore.h` do not change. `NRF52Board` supplies the command,
boot confirmation, watchdog servicing, and deferred reboot. The sensor example
receives the missing `onBootComplete()` call; repeater and room already have it.

```text
start loraota 912.000 600
```

Copy the session key from the reply to the direct LoRa sender. Reboot is scheduled
after ten seconds, deferred while a radio transmission is active. Existing mesh
radio preferences are left intact. If no firmware DATA is accepted in 600 seconds,
the bootloader returns to the healthy existing application. Once writing begins,
there is no old-image rollback. An interrupted transfer requires re-transfer or
USB recovery. `start ota` returns an explanatory error with this bootloader because
its BLE DFU transport has been removed; application BLE itself is unaffected.

The first boot after LoRa update has a 60-second watchdog. After setup completes,
the main loop feeds it; after ten seconds the app writes a persistent confirmation
word in the existing bootloader settings page. A failed initial boot returns to
LoRa recovery. The SoftDevice flash API is used when enabled; otherwise the write
uses NVMC. Confirm the hardware behaviour before deploying remotely.

Run the parser test from the repository root:

```sh
g++ -std=c++11 -Wall -Wextra -Werror -fsanitize=undefined -I src tests/lora_ota/test_parser.cpp -o /tmp/test_lora_parser
/tmp/test_lora_parser
```

## Files needed to adapt a modified v1.18.0 tree

Best: upload a source ZIP/tar archive excluding `.git`, `.pio`, build outputs,
credentials, and live node configuration. Include untracked source files and
`platformio.ini` / any custom PlatformIO files.

For a smaller upload, provide the following files and directories from your tree:

* `src/helpers/NRF52Board.cpp` and `src/helpers/NRF52Board.h`
* `src/helpers/CommonCLI.cpp`, `src/helpers/CommonCLI.h`, and `src/MeshCore.h`
  (integration context, even though this patch does not change them)
* `examples/simple_repeater/main.cpp`, `examples/simple_room_server/main.cpp`,
  `examples/simple_sensor/main.cpp`
* `variants/rak4631/` and `variants/rak3401/` in full, including PlatformIO settings,
  board classes, radio pin definitions, and targets
* `platformio.ini` and any custom PlatformIO configuration / build scripts
* `boards/rak4631.json`, `boards/rak3401.json`, and all linker scripts used by your builds
* Any modified `src/helpers/radiolib/` files or custom watchdog / power-management code

Also state the exact environment names you build and the bootloader release
currently installed on each board. If source is tracked in Git, a complete
`git diff --binary 81dbae592ffad40b4212bc0b37e82b38da08f4bc` plus all untracked source
files can substitute for the full archive. That diff includes committed/staged/
unstaged tracked changes relative to the baseline, but does not include untracked
files by itself.

The patch has not yet been checked against your modified tree.
