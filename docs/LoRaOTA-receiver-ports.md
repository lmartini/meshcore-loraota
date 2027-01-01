# LoRaOTA receiver expansion for HSMv1 2.9.2

This patch adds 42 receiver configurations to both build families. It keeps the existing LoRaOTA frames, adaptive speed policy and version strings. Hardware validation is pending.

## Deployment

1. Rebuild the sender and any HSM repeater that may serve as the final hop. Older images cannot identify IDs 4001–4018. Automatic routing may select a different final hop on the next transfer.
2. Install a receiver-capable application using an update method the device already supports. A relay lacking the receiver cannot accept its first receiver image through LoRaOTA. RAK4631 requires a matching LoRaOTA bootloader and mailbox layout. An application update cannot install the bootloader or change an ESP32 partition table.
3. On ESP32-S3, check `loraota status` for `slots=ok`. The installed layout must have two matching slots. The 8 MiB layout uses 0x330000-byte slots and the 16 MiB layout uses 0x640000-byte slots. The common sender limit remains 0x330000 bytes.
4. Select the application BIN for the exact role, hardware, bridge and display. Several variants share an ID. For RAK4631 use the application BIN extracted from the DFU ZIP. Follow the [direct or HSM update instructions](HSMv1.md). After reboot, verify the target with `ver` and a normal command.

## Additional configurations

Six variants reuse existing IDs. These are the ESP-NOW bridges for E290 (2900), E290 2W (2902) and XIAO S3 WIO (3233), plus RAK4631 Ethernet and RS232 serial 1 and 2 (4631). ESP-NOW pauses during LoRaOTA and resumes after reboot.

The other 36 configurations use these 18 profiles. Bridge variants inherit the hardware ID. RC32 without a display also uses 4009. The drive column gives SX1262 output before any external amplifier.

| Hardware profile | ID | Flash (MiB) | Drive (dBm) |
| --- | ---: | ---: | ---: |
| `Heltec_v3` | 4001 | 8 | 22 |
| `Heltec_WSL3` | 4002 | 8 | 22 |
| `Heltec_Wireless_Paper` | 4003 | 8 | 22 |
| `Heltec_Wireless_Tracker` | 4004 | 8 | 22 |
| `Heltec_E213` | 4005 | 16 | 22 |
| `Heltec_T190` | 4006 | 16 | 22 |
| `RAK_3112` | 4007 | 8 | 22 |
| `Xiao_S3` | 4008 | 8 | 22 |
| `heltec_rc32` | 4009 | 16 | 22 |
| `heltec_tracker_v2` | 4010 | 8 | 9 |
| `heltec_v4` | 4011 | 16 | 10 |
| `heltec_v4_tft` | 4012 | 16 | 10 |
| `heltec_v4_r8` | 4013 | 16 | 10 |
| `heltec_v4_r8_tft` | 4014 | 16 | 10 |
| `heltec_v4_expansionkit` | 4015 | 16 | 10 |
| `LilyGo_TDeck` | 4016 | 16 | 22 |
| `LilyGo_TETH_Elite_sx1262` | 4017 | 16 | 8 |
| `T_Beam_S3_Supreme_SX1262` | 4018 | 8 | 22 |

## Build and check

Run from the project root with PlatformIO available. Use a separate install directory to keep the original release files.

```sh
make check-loraota
make release-list-combined
make install-Heltec_v3_repeater install-Heltec_v3_hsm_repeater INSTALL_DIR=../../firmware/receiver-test
make install-RAK_4631_hsm_repeater_bridge_rs232_serial1 INSTALL_DIR=../../firmware/receiver-test
```

The stock T190 legacy environment names end with an underscore. Use `make Heltec_T190_repeater_` or `make Heltec_T190_hsm_repeater`.

The legacy PlatformIO environment owns the receiver flags, source filters and layout. Its HSM counterpart inherits these settings. Keep the hardware registry in `examples/simple_sensor/lora_sender/S3Boards.def` with the Python tools. After changing a board, regenerate with `python3 tools/hsm_targets.py` and run `make check-loraota`. The release checker also validates the command strings and board marker inside each receiver image.
