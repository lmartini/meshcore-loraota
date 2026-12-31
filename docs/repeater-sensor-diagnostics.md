# Repeater sensor identification and diagnostics

The release repeater targets RAK_3401_repeater, RAK_4631_repeater,
Xiao_nrf52_repeater, Xiao_S3_WIO_repeater_loraota and
SenseCap_Solar_repeater_loraota enable the same INA3221/INA219
identification path. SenseCap_Solar_repeater also inherits this change.

At startup the sensor manager checks the INA3221 manufacturer/die IDs at
I2C address 0x40, then considers INA219 if no INA3221 was identified.
INA219 has no unique ID; its detection uses register plausibility checks.
A missing monitor does not block startup. Telemetry CH2-CH4 remain reserved:
INA3221 supplies up to three channels; INA219 supplies CH2 only.

RAK3401 and SenseCAP Solar previously used INA3221 address 0x42 without
this identification path. If your module is strapped to 0x42, change
TELEM_INA3221_ADDRESS in its repeater build_flags before compiling. The
address is a build setting, not a runtime CLI setting. This change does
not alter battery.source or its saved INA3221 address/channel settings.

Commands (USB serial CLI or authenticated remote repeater management CLI):

    ina status
    bme status

Example INA3221 response:

    power=INA3221 channels=3 CH2:ok CH3:ok CH4:ok

Example with no power monitor detected at startup:

    power=none channels=0 CH2:none CH3:none CH4:none

ina status reports startup identification and initialized channel availability,
not live voltage readings or hot-plug detection. Reboot after changing sensors.
On builds without INA auto-identification it explicitly reports that the feature
is not enabled, rather than incorrectly reporting a missing sensor.

bme status reads Bosch chip IDs at 0x76 and 0x77 on the configured sensor I2C
bus, without resetting or initializing any sensor. The reply matches the
existing sensor application's diagnostic format:

    BME 76=0x60 77=0xFF

0x60 = BME280, 0x58 = BMP280, 0x61 = BME680; 0xFF = no response/read failure.
These IDs confirm bus presence, not successful driver initialization. On RAK
nRF52 boards, pwrdir and pwrout also report P1.02 direction/output latch,
as in the existing sensor diagnostic. They are not a measured supply voltage.

The shared CLI now provides these diagnostics for EnvironmentSensorManager
backends. Other sensor backends return an explicit unavailable message.
Existing sensor application command handlers and output are unchanged.

Xiao_nrf52_repeater now disables the Adafruit BME680 driver when BSEC is
selected, matching RAK4631 and XIAO S3; BME280 support remains enabled.
No additional BMA or AHT30 driver is introduced by this patch.
