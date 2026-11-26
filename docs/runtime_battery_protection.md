# Runtime battery protection (custom v3.6 patch)

## Scope

This patch adds **runtime** battery protection for the existing `simple_repeater` and
`simple_sensor` applications on:

- `RAK_3401_repeater`, `RAK_3401_sensor`
- `RAK_4631_repeater`, `RAK_4631_sensor`
- `Xiao_nrf52_repeater` and new `Xiao_nrf52_sensor`

The common code is also available to other `simple_repeater` and `simple_sensor`
firmware targets that explicitly enable both `NRF52_POWER_MANAGEMENT` and
`RUNTIME_BATTERY_PROTECTION` *and* implement voltage wake correctly. This patch
has **not** enabled those two defines across unrelated boards or non-nRF52 sensors.
Companion radios and room servers do **not** run the new periodic protection.
Ethernet/PoE variants are excluded from the new runtime monitor.

## Defaults

| Key | Value |
| --- | --- |
| `battery.protect` | `on` |
| `battery.warn` | `3500` mV; **serial warning only** |
| `battery.shutdown` | **`3000` mV** |
| `battery.recover` | `3800` mV |
| `battery.check.interval` | **`300` seconds** |
| `battery.recovery.delay` | `600` seconds |

**Existing boot protection is unchanged:** RAK3401/RAK4631 radio startup still
requires **>3300 mV** in `RadioStartup.h`, and board `PWRMGT_VOLTAGE_BOOTLOCK`
remains 3300 mV. The XIAO now enables its already-defined 3300 mV boot-protection
path as well, in addition to the shared 3300 mV radio-start gate.

## Normal runtime

1. Do not touch the radio or flash every five minutes: only sample `getBattMilliVolts()`.
2. Ignore nonsensical (<1000 mV or >5000 mV) initial ADC samples and skip
   battery protection when USB VBUS is detected.
3. Issue a serial warning below `battery.warn`.
4. If the initial voltage falls below `battery.shutdown`, take two more readings,
   250 ms apart. Only then shut down, if **all three** are below cutoff.
5. Call the board's `initiateShutdown(SHUTDOWN_REASON_LOW_VOLTAGE)` through
   `shutdownForLowBattery()`. This uses the existing LPCOMP + VBUS wake and
   SYSTEMOFF implementation. RAK3401 disables its front-end/peripheral rail;
   RAK4631 disables its radio front-end, relay and switched sensor rail;
   XIAO holds the SX1262 in reset and releases the I²C bus.

### Recovery

The existing LPCOMP reference selects *an approximate hardware wake voltage*.
It is not programmable to any arbitrary millivolt threshold through the CLI.
After an LPCOMP wake from this runtime shutdown, **before SX1262 initialization**
we wait in FreeRTOS tickless-idle System ON mode until the ADC indicates a
battery voltage of at least `battery.recover` **continuously** for
`battery.recovery.delay` seconds. If voltage falls, the hold timer restarts.
During this hold, battery voltage and USB VBUS are checked immediately on entry
and after every one-second recovery-task sleep; the bootloader watchdog is
serviced on each iteration. Connecting USB during the hold bypasses the remainder
of the delay. A below-threshold or invalid (>5000 mV) reading restarts the hold;
this restart is logged on serial. The hold uses elapsed native RTOS ticks with
wrap-safe subtraction, not an exact sampling deadline. The 600-second default
is the stable-voltage hold duration, not the voltage sampling interval.
The LoRa reset pin is held low. If the battery does not
recover, the device remains in this pre-radio wait; the CPU is not in SYSTEMOFF
for the entire hold period, and the actual supply current must be measured.

USB VBUS bypasses the runtime protection and recovery delay. This bypass does
not necessarily apply to PoE or a dedicated solar charger that supplies only
VBAT, because `isExternalPowered()` examines nRF52840 USB/VBUS status.

This does not add a periodic wake source to SYSTEMOFF: the existing LPCOMP or
VBUS hardware wake must first restart the CPU. Once the recovery hold ends,
the separate >3300 mV radio startup gate and 30-minute radio retry remain in
effect, including on USB. Checks here occur when the recovery task runs, not
inside each unrelated hardware interrupt.

## Configuration commands

Run from USB serial or an authenticated admin MeshCore CLI session:

```
battery
battery status
battery.protect on
battery.protect off
battery.warn 3500
battery.shutdown 3000
battery.recover 3800
battery.check.interval 300
battery.recovery.delay 600
battery reset
```

Each change is committed to alternate `/batp0.bin` / `/batp1.bin` records in
InternalFS, with sequence number, checksum and read-back verification. The
persistent storage is separate from the node identity, sensor interval,
existing node preferences, relay state and threshold stores.

Valid configuration limits: shutdown 2500..3500 mV, recovery >=3300 mV and
at least shutdown+200 mV, warn >=shutdown and <=4200 mV, interval
60..3600 s, recovery delay 0..7200 s.

**Caution:** A cell discharged to 0–1.8 V needs hardware battery protection.
Firmware cannot prevent complete depletion once the MCU is unpowered or a
sensor is wired to an unswitched supply. In particular, the XIAO board has
no generic switched sensor power rail: external sensors may continue drawing
current even in SYSTEMOFF. A 300-second check period also permits additional
battery sag between checks. Validate at low temperatures and at maximum TX
power before installing on inaccessible repeater sites.

## Validation

Native regression tests:

```
./tests/battery_guard/run.sh
./tests/radio_startup/run.sh
```

Target firmware builds (requires a configured PlatformIO toolchain and installed
libraries):

```
pio run -e RAK_3401_repeater
pio run -e RAK_3401_sensor
pio run -e RAK_4631_repeater
pio run -e RAK_4631_sensor
pio run -e Xiao_nrf52_repeater
pio run -e Xiao_nrf52_sensor
```

**Physical tests required:** battery sweep under TX load; supervisor reset and
LPCOMP wake at each actual board's resistor-divider voltage; recovery hold;
repeated solar charge/discharge; current draw in SYSTEMOFF; sensor power and
relay state. Native tests do not certify MCU-specific register behavior.
