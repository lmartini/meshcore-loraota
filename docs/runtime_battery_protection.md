# Repeater and sensor battery management

This integration covers RAK4631, RAK3401 and XIAO nRF52 repeater/sensor builds
with `NRF52_POWER_MANAGEMENT` and `RUNTIME_BATTERY_PROTECTION`. Ethernet/PoE
configurations are excluded. Room servers do not run this runtime monitor.
E290 companions use [separate protection](e290_companion_battery_protection.txt).

## CPU ADC defaults

| Setting | Default |
| --- | --- |
| Protection | Enabled |
| Warning | 3500mV, serial warning |
| Cutoff | 3000mV |
| Recovery | 3800mV |
| Runtime check | 300 seconds |
| Recovery hold | 600 seconds |

Three low samples, 250ms apart plus measurement time, confirm cutoff. CPU mode
uses board-specific SYSTEMOFF/LPCOMP recovery. USB VBUS bypasses CPU runtime
protection/recovery hold; it does not bypass the separate >3300mV radio startup
gate. Voltage is sampled after each one-second recovery task sleep, with
watchdogs serviced; the hold timer does not suppress sampling.

RAK and XIAO server board initialization defers the early radio/battery startup
path until persistent settings are available. CPU mode then uses the common
radio startup gate. Failed radio initialization sleeps/retries at 30-minute
intervals. Unrelated companion board initialization is not changed by this path.

## Commands and flash persistence

```text
battery status
battery config
battery.protect on
battery.warn 3500
battery.shutdown 3000
battery.recover 3800
battery.check.interval 300
battery.recovery.delay 600
battery reset
```

Successful changes are immediately written and read-back verified in alternating
internal-flash records `/batp0.bin` and `/batp1.bin`. Checksums and sequence numbers
select the newest valid record after restart. Source, INA address/channel,
thresholds, enable and timing settings survive a complete loss of power. Existing
version-1 records migrate as CPU configurations; no RTC-only configuration is used.
Filesystem erasure or damage to both records can still remove the configuration.

## INA3221 and boosted batteries

See [full INA3221 instructions](ina3221_battery_protection.txt). Example selection:

```text
battery.source ina3221 1 0x40
battery.limits <warning_mV> <shutdown_mV> <recovery_mV>
```

Replace the placeholders with limits appropriate for the actual battery/pack.
These are physical INA channels 1..3. A healthy INA supplies ALL battery-management
voltage decisions; the boosted CPU rail is not a valid indication of battery state.
INA recovery uses SYSTEMON polling, not the CPU voltage comparator. Every INA-mode
boot qualifies the configured recovery voltage and hold time before starting radio.

If INA is missing, wrong, unresponsive or returns invalid data, CPU fallback is
automatic: warning 3500mV, cutoff 3000mV, startup >3300mV and no recovery hold.
The saved INA configuration stays intact. Each scheduled check probes INA again;
recovery probes every second. Returning INA data automatically becomes authoritative.
Cutoff confirmation never combines measurements from different sources.

`battery status` reports active source/limits; `battery config` reports saved
source/limits. Fallback favors keeping the node operational, but cannot protect
actual LTO charge state through a regulated boost output. A valid zero INA voltage
is low battery, not sensor absence. The boost and monitor still consume power
in recovery; this is not a hardware battery disconnect.

## Validation status

Host tests cover record migration, interrupted writes, source selection, INA
conversion/fault handling, hotplug/fallback, tick wrap and startup-gate integration.
The latest INA changes have not completed a full cross-build or physical power-loss,
USB hotplug, battery-sweep and sleep-current test in this work environment.
Release notes must report those separately for each board.
