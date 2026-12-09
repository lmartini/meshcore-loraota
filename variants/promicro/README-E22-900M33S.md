# ProMicro nRF52840 + Ebyte E22-900M33S repeater

PlatformIO environment: `ProMicro_E22_900M33S_repeater`
Configuration: `variants/promicro-e22-m33s/platformio.ini`

## LoRa OTA (2.7.3)
This repeater requires the dedicated promicro_e22_900m33s bootloader for
radio updates. Its protocol board ID is 9033, with S140 6.1.1, application
start 0x26000, and the standard OTA mailbox. Do not substitute RAK or XIAO
firmware. Update the OTA companion to a build from this source as well:
previous senders reject the new board ID. The bootloader uses the same raw
GPIO map and +8 dBm chip drive as this repeater, including for GFSK.

Stock bootloaders cannot install themselves via this radio protocol.
The MeshCore board string identifies the application; get bootloader.ver
alone does not identify the installed board/SoftDevice or verify that BLE
bootloader upgrades are supported. On a unit accessible only via the
ordinary mesh, leave the existing repeater running. Commission an identical
unit locally, with USB/SWD recovery available, before deployment.

For a commissioned unit use start loraota 912.000 600 (substitute the intended
frequency) and select the matching ProMicro application .bin on the updated
sender. The DFU application .zip and the bootloader package are separate files.

## Patch application repair (v2)

The earlier patch attempted to edit `variants/promicro/PromicroBoard.h` and
insert this environment into `variants/promicro/platformio.ini`. Those two
context hunks did not match the user's checkout. This revision does not
modify either file. It defines the environment in its own directory, which
MeshCore loads through the root `variants/*/platformio.ini` wildcard. It
retains the new radio class, target-header wiring assertions and PR CI job.

The shared board manufacturer string remains `ProMicro DIY`; this is a
cosmetic difference from v1, not a change to the pin map. The environment
and default advertised name still identify the E22-M33S target.

Apply v2 **instead of** v1, not on top of it. A failed `git apply --check`
does not change the working tree. Do not force application with `--reject`.
Check the patch first and compile on the actual checkout before flashing.
No exact user commit, full firmware build or hardware test is established
by the application repair.

This headless target is for the Tenstar / nice!nano-style nRF52840 ProMicro,
using MeshCore's existing `promicro_nrf52840` board definition and standard
ProMicro wiring. It is not the ESP32 target in `variants/generic-e22` and is
not the alternative `EASYPROMICRO` pin arrangement. Existing targets are
unchanged. Board-clone power circuitry and bootloader compatibility still
need verification on the actual hardware.

## Wiring

The Arduino column is the index into `g_ADigitalPinMap[]`, not a physical
header position and not the raw nRF52840 GPIO number.

| Signal | nRF52840 GPIO | MeshCore Arduino index |
| --- | --- | --- |
| E22 RXEN, pad 6 | P0.17 | 2 |
| E22 NSS / chip select | P1.13 | 13 |
| E22 SCK | P1.11 | 12 |
| E22 MOSI | P1.15 | 14 |
| E22 MISO | P0.02 | 15 |
| E22 BUSY | P0.29 | 16 |
| E22 DIO1 / IRQ | P0.10 | 11 |
| E22 NRST | P0.09 | 10 |
| Sensor SDA | P1.04 | 8 |
| Sensor SCL | P0.11 | 7 |

Connect E22 pad 7 (TXEN) to E22 pad 8 (DIO2), not to a separate MCU GPIO.
The inherited variant enables DIO2 RF switching, uses RXEN index 2 and
sets the DIO3 TCXO supply to 1.8 V. Do not change RXEN to Arduino index 17:
that index is P0.31, the board battery ADC input. The target's static
assertions detect changes to the expected Arduino-index configuration.

Power the E22 from its appropriately rated supply, not from the ProMicro
3.3 V regulator or a GPIO. Use common ground and 3.3 V logic. This target
does not approve the clone's 5 V input wiring or its USB/battery power path.
A momentary MCU reset switch belongs between the board RST pad and ground;
leave the E22 NRST under the MCU's separate P0.09 control.

## External-PA protection

The E22-900M33S's advertised 33 dBm is amplified module output. Ebyte limits
the internal RF-chip power setting to 9 dBm. The referenced Meshtastic
ProMicro definition chooses 8 dBm for this module; this target also uses
8 dBm as its default and upper software limit.

`E22M33SRadio` overrides the virtual `setOutputPower(int8_t)` method. Calls
from radio initialization, restored settings and the MeshCore radio wrapper
are clamped to -9 through +8 dBm. Merely setting `LORA_TX_POWER=8` would not
protect against a saved or runtime request for 22 dBm. The override uses
RadioLib 7.8.1's non-optimized PA configuration so the conventional drive
setting is preserved. Do not bypass this class with lower-level raw PA
register writes or assume that other E22 models use the same limit.

**The CLI value is chip-drive dBm, not measured antenna-port output.** There
is no gain-offset calibration in this patch. The upstream preferences/UI
may retain and echo an excessive requested value even though the hardware
setter clamps it. Use `set tx 8` (or lower) and `get tx` when commissioning;
do not enter 33 to request the module's advertised output power. Measure RF
output with suitable attenuation and a load before considering a public
release. A software limit is not a calibrated RF measurement.

## Sensors and measurements

INA3221, AHT20/AHTx0, BMP280 and BME280 drivers are enabled. No OLED, GPS or
application button is required. Use either the AHT20 + BMP280 combination
or a BME280 as appropriate; all sensors share the configured I2C bus.

The stock INA3221 driver defaults are an address of `0x42`, three channels
and one `0.100` ohm shunt value applied to all channels. These are upstream
defaults, **not verified properties of your breakout**. Verify the address
strap and each installed shunt before trusting measurements. The optional
flags are `TELEM_INA3221_ADDRESS`, `TELEM_INA3221_NUM_CHANNELS` and
`TELEM_INA3221_SHUNT_VALUE` (ohms). Change the address and shunt flags to the
measured hardware values in this environment or a local derived environment.
Different shunts on different channels require a separate per-channel
driver calibration change; that change is not part of this patch.

Your physical channel meanings remain CH1 panel-to-controller, CH2
controller-to-battery and CH3 converter-to-system. Current sign depends on
shunt orientation. Published telemetry channel identifiers depend on which
other sensors are detected; they are not necessarily 1, 2 and 3. The normal
board battery-status value still comes from the ProMicro ADC, not INA3221
CH2. This firmware neither provides MPPT charging control nor substitutes
for battery protection or adequate converter sizing.

## Build, test and release

From a complete MeshCore checkout with its build dependencies installed:

```sh
python3 variants/promicro/tests/test_e22_m33s_power.py
pio run -e ProMicro_E22_900M33S_repeater
pio run -e ProMicro_repeater
FIRMWARE_VERSION=local-e22m33s-v2 \
  bash build.sh build-firmware ProMicro_E22_900M33S_repeater
```

The first command is a host C++ test using a minimal RadioLib API mock.
It is not a firmware build. The two PlatformIO commands compile the new
variant and the unchanged ProMicro regression target. `build.sh` packages
nRF52 outputs, including UF2 and DFU ZIP, under `out/`.

The repeater release workflow obtains targets dynamically from:

```sh
bash build.sh get-repeater-firmwares-to-build
```

Run target discovery before packaging: upstream `build.sh` clears `out/`
even for this discovery command. Preserve any existing artifacts first.

The new name ends in `_repeater`, so no hard-coded release matrix addition
is needed. This patch adds both ProMicro builds to PR CI and runs the host
guard test for the M33S target. After merging the change, the existing
`repeater-*` tag workflow discovers it and creates a draft release on tag
builds. A manual workflow run builds artifacts but does not create the
tag-triggered release. In a fork, after successful CI and hardware tests,
use a new, clearly named `repeater-*` tag to distinguish a custom release.
Do not move an existing upstream release tag. Official release inclusion
requires maintainer acceptance; applying the patch does not publish it.

Check the M33S job and its actual assets: the shared release workflow allows
individual target failures, so a release appearing is not proof this target
built successfully. Web-flasher catalog inclusion is a separate concern
and is not implemented here.

## Required hardware acceptance checks

Commission into a suitable RF load, not an unconfigured antenna system.
The target inherits the upstream radio-frequency profile rather than a
country-specific or locally coordinated preset. Set the intended permitted
frequency, bandwidth, spreading factor and coding rate; change the default
admin password before deployment. Confirm RXEN high in receive and low
in transmit, with DIO2/TXEN controlling the opposite transmit phase. Confirm
TX voltage at the module, repeated TX/RX transitions, reset recovery and
cold start near the battery cutoff. Check current polarity, calibration
and sensor presence. None of these physical tests is established by the
host mock test or by a successful compile.

## Source references

v2 rechecked the public `dev` views of the root configuration, ProMicro
variant/target files, build script and PR workflow on December 6, 2026.
These views do not establish the user's local commit or a byte-identical
complete checkout. The guard implementation is unchanged from v1. The
following links document the original review; the v2 application repair
is not claimed to be tested on a network-cloned release or dev checkout.

- MeshCore release: https://github.com/meshcore-dev/MeshCore/releases/tag/repeater-v1.19.0
- ProMicro: https://github.com/meshcore-dev/MeshCore/tree/repeater-v1.19.0/variants/promicro
- ESP32 E22: https://github.com/meshcore-dev/MeshCore/blob/repeater-v1.19.0/variants/generic-e22/platformio.ini
- Initialization: https://github.com/meshcore-dev/MeshCore/blob/repeater-v1.19.0/src/helpers/radiolib/CustomSX1262.h
- Runtime setter: https://github.com/meshcore-dev/MeshCore/blob/repeater-v1.19.0/src/helpers/radiolib/RadioLibWrappers.cpp
- Sensors: https://github.com/meshcore-dev/MeshCore/blob/repeater-v1.19.0/src/helpers/sensors/EnvironmentSensorManager.cpp
- RadioLib API: https://github.com/jgromes/RadioLib/blob/7.8.1/src/modules/SX126x/SX1262.cpp
- Ebyte specifications: https://www.cdebyte.com/products/E22-900M33S/1
- Wiring reference: https://github.com/meshtastic/firmware/blob/develop/variants/nrf52840/diy/nrf52_promicro_diy_tcxo/variant.h
- Release discovery: https://github.com/meshcore-dev/MeshCore/blob/repeater-v1.19.0/build.sh
- Release workflow: https://github.com/meshcore-dev/MeshCore/blob/repeater-v1.19.0/.github/workflows/firmware-builder.yml
