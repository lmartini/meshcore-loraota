# Phase 2 • RAK4631 radio ownership and noise survey

Base is v1.19, LoRaOTA 2.8.2 at `570f460ca4bf`. Use the incremental patch
if Phase 1 is present. Otherwise use the combined patch. Apply one.

```sh
git apply --check meshcore-v1.19-hsm-phase2.patch
git apply meshcore-v1.19-hsm-phase2.patch
make -C hsm/tests check
pio run -e RAK_4631_hsm_repeater
```

The new target inherits the stock RAK4631 repeater, including LoRaOTA,
battery protection, sensor support, neighbor discovery and flash layout.
The radio continues to use the existing MeshCore settings. Check `get radio`
before a remote test. A fresh installation inherits the stock defaults.

## First bench test

Use USB serial at 115200 with carriage return, or the authenticated admin
CLI. Keep HSM disabled. Start with one channel.

```text
get hsm
get radio
scan noise 912 912 1
get noise.status
get noise 912
get radio
```

Wait for `done`. Confirm reception and a successful two-way message on the
original MeshCore channel. Repeat over the air. A remote sweep waits for
successful local transmission of its reply, then allows 300 ms before
handoff. A missing reply, a TX failure or a busy queue can prevent the scan.
The remote operator can retrieve results after the repeater returns.

```text
scan noise 902.5 927.5 0.5
get noise.status
get noise
get noise page 2
get noise manual 912
```

This sweep has 51 inclusive centers. It takes the radio away from MeshCore
for at least 5.1 seconds plus settling, retunes and loop overhead. Check
`away` for accumulated milliseconds. Use local `scan noise cancel` while away.
A radio tuned elsewhere cannot hear a remote cancel. Cancellation, a failed
sample, low voltage and a deadline restore the live frequency, bandwidth,
SF, receiver and IRQ callback. TX power, gain, CR, sync word and preamble
stay unchanged. A restoration failure inhibits mesh dispatch and retries
every 500 ms. Inspect `get noise.status` locally for `restore-error`.

## Background measurements

```text
set noise.range 902.5 927.5 0.5
set noise.background on
get noise.status
get noise background
get noise background page 2
get noise background 912
set noise.background off
set noise.range clear
```

Background scanning defaults off. An empty grid uses the HSM pool. Each visit
takes ten instantaneous RSSI readings at least one millisecond apart after
a 3 ms settle, on one frequency every 9–11 s. Active reception, pending TX,
temporary radio settings, reboot, LoRaOTA, reservations and low voltage
preempt scanning. Skipped visits extend the nominal 8.5 minutes per sweep.
On battery, the runtime warning threshold gates measurements.

Manual snapshots use 100 readings per center and stay separate from the
last eight background visits. The first automatic ranking needs four visits
per channel, about 34 minutes on a full grid without skips. Samples expire
after two hours. Results older than 30 minutes are stale. Results are in RAM.
Pages sort by status, quietest P95, then lowest busy percentage. An asterisk
marks a survey-only frequency. A question mark means no data. Busy is the
fraction above P10 + 6 dB. Detail shows dBm, age in seconds and sample count.
The profile is SF5/BW500. A manual sweep never changes the HSM pool.

## HSM settings

The supplied site policy accepts centers from 902.250 to 927.750 MHz.
Adjust the two center limits in `hsm/platformio.ini` for a different site.
These limits govern this survey build. The existing MeshCore channel is
excluded from the HSM pool. An explicit RX grid may include it.

| Commands | Behavior |
| --- | --- |
| `get hsm`, `get hsm.freq page 1`, `get hsm.limits` | Show status, ordered pool and configured limits. |
| `set hsm.freq 912,917,922` | Replace up to 51 entries. Use `clear` to empty the pool. |
| `set hsm.freq1 912`, `set hsm.freq2 917`, `set hsm.freq3 922` | Set fixed entries in order. |
| `set hsm.freq+ 924` | Append a single center when a remote command would be too long. |
| `set hsm.auto on`, `set hsm.gfsk on`, `set hsm.critical on` | Store individual policy flags. Each accepts off. |
| `set hsm.password <value>`, `set hsm.enable on` | Provision a verifier first. An empty password disables HSM. Use a unique test value. |
| `set hsm.enable off` | Retain frequencies and disable participation. |
| `set hsm.service.min 1`, `set hsm.critical.min 3` | Set service floors from 1 to 5 seconds. |
| `set hsm.login.timeout 3600`, `set hsm.cooldown 60` | Configure seconds from 0 to 86400. |
| `set hsm.maxsession 180`, `set hsm.maxhour 600`, `set hsm.maxuser 300` | Set limits from 1 to 3600 seconds. |

Settings use alternating checked files under InternalFS. The flags and
limits provision later transfers. Phase 2 implements administrative CLI
and receive-only surveys. It has no HSM login exchange, DATA transmitter,
camera or firmware staging service. Ordinary MeshCore transmissions remain
enabled outside the measurement interval. Phase 3 adds single-hop HSM-1.

## Build and validation

| RAK4631 target | Static RAM | Flash |
| --- | ---: | ---: |
| Stock before and after | 44,456 B | 532,384 B |
| HSM Phase 2 | 52,064 B | 563,816 B |
| Increase | 7,608 B | 31,432 B |

Built using PlatformIO 6.1.19, Nordic nRF52 11.1.0, GCC 14.2.1 and RadioLib
7.8.1. The stock application bytes matched except for the compile timestamp.
The HSM tests exercise access checks, malformed grids, 51-channel sweeps,
reply gating, bounded handoffs with queued traffic, wraparound, low battery,
failed settings writes, cancellation, SPI failures and RX restoration using
a simulated radio. Check real RF behavior, timing, current and persistence
on the bench before deploying to an unattended repeater.
