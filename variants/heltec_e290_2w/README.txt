Heltec_E290_2W - Ebyte E22-900M33S
================================

Hardware
--------
This variant replaces the E290's HT-RA62 with an Ebyte E22-900M33S
(SX1262, 850-930 MHz, external PA/LNA). It is not for Ebyte UART modules.
Remove/disconnect the original radio; do not leave both radios selected on
these SPI/control lines. Existing E290 display, buttons and storage are reused.

Ebyte pin/signal                  E290 connection
6  RXEN                          GPIO17
7  TXEN                          Ebyte DIO2 (pin 8); jumper these module pins
13 DIO1                          GPIO14
14 BUSY                          GPIO13
15 NRST                          GPIO12
16 MISO                          GPIO11
17 MOSI                          GPIO10
18 SCK                           GPIO9
19 NSS                           GPIO8
9,10 VCC                         Suitable regulated 5 V radio supply
GND pins                         Common ground with E290 and radio supply
ANT                              Suitable 850-930 MHz antenna

RXEN is high only in receive mode. The SX1262's DIO2 controls TXEN.
A pulldown on RXEN is recommended to keep it inactive while the MCU resets.
Do not connect TXEN to an additional MCU output with this configuration.
GPIO17 is reserved for this variant and cannot also be used by a sensor.
The TCXO uses DIO3 at 1.8 V, as required by the Ebyte module.

The manufacturer specifies approximately 1.2 A transmit current at 5 V and
33 dBm output. Use a radio supply with adequate transient margin (a regulated
5 V / 2 A supply is a reasonable starting point), short power wiring, and local
decoupling. Do not power the PA from the E290's 3.3 V/VEXT output. SPI and
control signals remain 3.3 V logic. The radio supply must not exceed 5.5 V.
Actual RF output depends on supply, frequency, module and antenna matching;
this software does not measure or guarantee 2 W output.

Power settings
--------------
The CLI/app power value is the SX1262 drive setting, NOT amplified RF output.
Default and maximum drive: 8 dBm. This is a conservative limit below the
manufacturer's stated 9 dBm maximum chip drive. Do not change it to 22 or 33.
The standard SX1262 PA configuration is used (RadioLib PA optimization off).

The CustomSX1262 driver clamps all ordinary power requests to -9..8 dBm,
including old preferences, normal mesh operation, LoRa OTA and GFSK OTA.
The legacy dedicated sender uses its own explicit 8 dBm configuration.
The companion advertises 8 dBm as its maximum adjustable chip-drive setting.
An existing saved setting below 8 remains in use for normal companion mode.
OTA uses maximum drive. Existing MeshCore frequency/channel settings remain.

Build environments
------------------
Heltec_E290_2W
  Default alias: companion BLE/Wi-Fi with LoRa/GFSK OTA sender support.
  First boot transport and saved preferences follow the existing E290 code.

Heltec_E290_2W_companion_ble
Heltec_E290_2W_companion_wifi_ota
Heltec_E290_2W_companion_ble_wifi_ota
Heltec_E290_2W_companion_wifi_ota_8MB
Heltec_E290_2W_companion_ble_wifi_ota_8MB
Heltec_E290_2W_companion_usb
Heltec_E290_2W_repeater
Heltec_E290_2W_repeater_bridge_espnow
Heltec_E290_2W_room_server
Heltec_E290_2W_kiss_modem
Heltec_E290_2W_lora_ota_sender
Heltec_E290_2W_lora_ota_sender_8MB

Each environment inherits its corresponding existing E290 environment, with
only radio-specific overrides. Source filters, libraries, filesystem layout,
USB, display and controls remain inherited. The legacy dedicated sender
retains its previous feature set; use the companion OTA build for current
adaptive LoRa/GFSK features. RCLI remains enabled where the role supports it.
No existing environment selects HELTEC_E290_2W.

Apply and build
---------------
From your existing patched MeshCore source tree, with the ZIP extracted to
../Heltec_E290_2W/:

  git apply --check ../Heltec_E290_2W/heltec_e290_2w.patch
  git apply ../Heltec_E290_2W/heltec_e290_2w.patch
  ~/.venvs/meshcore/bin/pio run -e Heltec_E290_2W
  ~/.venvs/meshcore/bin/pio run -e Heltec_E290_2W -t upload

For a repeater, use -e Heltec_E290_2W_repeater instead.
Only select an _8MB environment if your E290 actually has 8 MB flash.
Do not erase or format storage merely to install this variant.
The generic ESP32 board definition is intentionally reused; the reported
manufacturer name becomes "Heltec E290 2W".

This is an incremental patch against the custom v1.18.0 tree used in this
project, not an unmodified mainline checkout. If git apply --check fails,
stop and rebase the patch against the affected local files; do not overwrite
whole files containing unrelated local changes.

Bench check after flashing
--------------------------
Check normal companion/repeater RX and TX, then OTA discovery, LoRa transfer,
GFSK transfer, downshift and return to companion. Verify RXEN is low during TX,
high during RX, and measure supply sag/current and RF output under load.
No physical E290/Ebyte hardware test was possible when preparing this patch.

References
----------
Ebyte product and pin definitions:
https://www.cdebyte.com/products/E22-900M33S/2
Ebyte E22-900M33S User Manual, sections 2.2, 2.3, 3 and 4.2:
https://manuals.plus/m/e90829caa7bab183e2471aa5018ac08936c9200a44b4c2719a0b842c0842a9d1_optim.pdf
Pinned RadioLib driver checked for virtual power dispatch in LoRa and FSK:
https://github.com/jgromes/RadioLib/blob/6d8934836678d8894e3d556550475b37dce3e2b6/src/modules/SX126x/SX1262.cpp
