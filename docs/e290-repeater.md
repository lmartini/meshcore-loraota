# E290 repeaters

| PlatformIO environment | Radio | OTA ID | SX1262 drive during OTA |
|---|---|---:|---:|
| Heltec_E290_repeater | Stock HT-RA62 | 2900 | 22 dBm |
| Heltec_E290_2W_repeater | E22-900M33S, RXEN GPIO17, TXEN DIO2 | 2902 | 8 dBm before amplification |

Install the matching repeater initially via USB, for example on the 2W:
~~~sh
~/.venvs/meshcore/bin/pio run -e Heltec_E290_2W_repeater -t upload
~~~
Uses the standard ESP32-S3 bootloader and default_16MB.csv. Switching from
a different partition layout can invalidate data. Back up settings, identity
and files before changing layouts. No nRF52 bootloader is used.

Log in as admin through a compatible RCLI companion. Check:
~~~text
rcli status
ina status
bme status
battery config
battery status
loraota status
~~~

## CLI on the e-paper display

All E290 and E290 2W repeater builds, including HSM and ESP-NOW bridges,
show the configured repeater name above the radio settings after startup.
The first CLI reply replaces those settings. Local commands, remote commands
and reliable CLI commands share the same display. No setup is required.

The screen keeps the latest 11 lines of 48 characters in RAM. Replies wrap
automatically. A new reply wakes the panel and a burst of replies can share
one refresh. Radio traffic can delay a refresh. The panel powers down after
20 seconds of inactivity and retains its last image.

**Replies are unredacted.** Passwords, private keys and OTA session keys
can remain visible even without power. To move a reply off the screen,
generate at least 11 new lines of output and verify the refresh before
removing power. The firmware does not save the display history to flash.

## Sensors and battery

I2C uses SDA 39, SCL 38. VEXT stays on while running, even with the display idle.
The shared drivers cover AHTx0, BME280/680, BMP085/280, SHTC3/4x, LPS22HB,
MLX90614, VL53L0X and INA219/226/260/3221. No RAK GPS provider. As on RAK3401,
telemetry checks INA3221 before INA219 at 0x40 and reserves CH2–CH4. Battery
management is independent of that scan. Self-voltage telemetry still uses the ADC.

CPU is the default. To select physical channel 2 on an INA3221:
~~~text
battery.source ina3221 2 0x40
battery status
battery config
~~~
Verify the live reading and source before changing limits. Channels are 1–3,
addresses 0x40–0x43. Use battery.limits WARN OFF RECOVER in mV, or battery.warn,
battery.shutdown and battery.recover individually. Other commands:
battery.protect on|off, battery.check.interval SECONDS, battery.recovery.delay
SECONDS, battery.source cpu, battery reset. Restore CPU-compatible limits before
switching back to CPU or use battery reset to restore all defaults.

Settings use two verified NVS records separate from companion settings. Defaults:
warn 3500, shutdown 3000, recover 3800 mV, checks every 300 s, recovery delay 600 s.
Runtime cutoff needs three low samples from the same source. The CPU boot gate
requires above 3300 mV even with runtime protection off. A working INA replaces
this gate with the configured cutoff when protection is enabled. A missing INA
falls back to CPU with 3500/3000 mV limits and the CPU boot gate without a
recovery hold. A boosted rail may not reflect actual cell voltage. The saved INA
is retried on subsequent checks and wakes. Recovery samples every 30 s. The hold
survives deep sleep in RTC memory, not complete power loss.

## Subsequent direct updates

Check for slots=ok. Rebuild and flash the sending companion from this tree once:
older senders do not recognize these board IDs. From its admin session send, for
example, start loraota 915.5 300. Select the matching raw application firmware.bin
from .pio/build/<environment>/, never a merged image. The common sender size cap
is 0x330000 bytes. The receiver checks the board ID and writes only the inactive
slot. The initial window expires if no transfer starts. After an interrupted
write it re-enters reception on reboot. Restart at byte zero using the same
session, or use USB serial: cancel loraota.
