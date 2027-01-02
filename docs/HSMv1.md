# HSMv1 user guide

MeshCore v1.19.0 | HSM repeater 2.9.2 | Legacy LoRaOTA 2.8.3 | HSM companion 3.8

**HSM v1 , untested.** Bench verification on physical radios is outstanding. Start with accessible equipment and a known recovery path.

## Your first update

Use the companion to send a local application image to a named repeater or sensor through one to ten HSM repeaters. The last repeater runs the existing direct LoRaOTA exchange with the target.

### Before you start

Use an HSM companion in normal companion mode. Choose an E290, E290 2W, Wio Tracker L1 Pro or Heltec V4 OLED. Connect to its local CLI over paired BLE or trusted Wi-Fi. Have a compatible application BIN in local storage, a reachable target, saved contacts and at least one enabled HSM relay. For first-time setup, complete sections 2 through 5 first.

### 1   Check the path

Run these on the companion. Substitute the exact name of the device that will receive the firmware. The example clears any old manual route.

~~~text
hsm route clear
hsm route "Valley Repeater"
hsm state
hsm route page 1
~~~

Wait for discovery to finish before requesting a page. Read the remaining pages. Check the entry marked `OTA`. That device will be updated. Every preceding device forwards the image.

### 2   Select and confirm

~~~text
hsm loraota "Valley Repeater"
~~~

Automatic routing runs again. On the E290, tap BOOT to browse files, tap USER to select, then check the target identity, board ID and image. Hold USER to confirm. Tap BOOT to go back before confirming. For Wio and V4 controls, see section 3.

### 3   Follow the transfer

~~~text
hsm state
hsm continuous
~~~

Expect one continuous session. After `LoRaOTA complete`, dismiss the result, reconnect to the target and issue `ver` there. Check that it reports the intended version and responds to a normal command.

> Updating a sensor? Use `hsm loraota "Valley Sensor"` and a matching sensor image. A repeater and a sensor can share a board ID. Verify the application role as well as the board.

## Hardware and image selection

### Identify the three roles

| Role | Supported equipment | Responsibility |
| --- | --- | --- |
| Sender | E290, E290 2W, Wio Tracker L1 Pro or Heltec V4 OLED with HSM | Reads the BIN, authenticates and starts the path. |
| Relay | HSM repeater with a supported SX1262 radio | Forwards blocks and acknowledges its link. Any can serve as last relay. |
| Target | Compatible LoRaOTA repeater or sensor | Receives the final direct transmission and installs its own application. |

The final direct link adds one RF link beyond the HSM relay count. Do not include the target as an `hsm hop`. A nearby target with no relay can use the existing direct sender workflow.

### Choose the target application

| Target hardware | Image ID | What to select |
| --- | --- | --- |
| RAK4631 | 4631 | Application BIN. For a repeater use the BIN extracted from its application DFU ZIP. |
| E290 | 2900 | Standard E290 application BIN for the target role. |
| E290 2W | 2902 | Dedicated 2W BIN for the modified radio hardware. |
| RAK3401 | 3401 | Extracted application BIN. |
| XIAO nRF52 | 52840 | Select `Xiao_nrf52` only. |
| SenseCAP Solar | 52840 | Select `SenseCap_Solar` only. |
| ProMicro E22 | 9033 | Use the 900M33S build. |
| XIAO S3 WIO | 3233 | Use the 8 MB dual-slot layout. Match the repeater or sensor role. |
| Additional ESP32-S3 configurations | 4001–4018 | See the [receiver table and upgrade order](LoRaOTA-receiver-ports.md). |

**XIAO nRF52 and SenseCAP Solar share an image ID.** Check the filename and hardware before sending. Other HSM variants can relay traffic. Updating a relay itself over LoRa requires a compatible receiver, bootloader and flash layout. The release includes XIAO S3 WIO and RAK4631 sensor applications. Bootloaders are separate.

### Local image checklist

The E290 picker reads regular files in `/ota` on local storage. Use a short, distinct name ending in `.bin`. It skips hidden names and names of 96 bytes or more and lists at most 32 files. The image must already be on the companion. Use the existing E290 image store. The wireless upload commands on the next page apply to the Wio and V4.

Do not select a DFU ZIP, a merged ESP32 factory image, a bootloader or a SoftDevice. Verify the downloaded checksums and keep the previous application available for recovery.

> A RAK4631 can forward a 1 MB file. Its own current application space is 712,704 bytes. The sender accepts ESP32 images up to 0x330000 bytes, subject to the actual target slot and local storage.

## Wio and Heltec V4 operation

### Load an image over the local wireless link

Use the HSM build listed in section 16. Run the helper from the source root. Replace the address and local file. The short destination name is what appears on the display. Keep the companion in normal mode and close any other client using the same link.

~~~bash
python3 -m pip install bleak
python3 tools/ota_companion_cli.py --ble AA:BB:CC:DD:EE:FF \
  --upload ./repeater.bin --name ridge29.bin
python3 tools/ota_companion_cli.py --ble AA:BB:CC:DD:EE:FF
~~~

Wio uses paired BLE with a negotiated payload of at least 176 bytes. It saves images to the root of local QSPI FAT. On a blank device only, use the sender's Format storage menu, then return to companion mode. Formatting erases existing images. Keep the volume mounted locally.

~~~bash
python3 tools/ota_companion_cli.py --tcp 192.168.1.45 \
  --upload ./repeater.bin --name ridge29.bin
python3 tools/ota_companion_cli.py --tcp 192.168.1.45
~~~

V4 uses the existing Wi-Fi configuration and TCP port 5000. Use only a trusted, isolated LAN. This connection is unencrypted. A new board needs a reachable Wi-Fi configuration before connecting. The V4 stores images under `/ota` on SPIFFS. Leave enough free PSRAM for the whole image. A 1 MB image is the intended size range.

### Check local storage

Use `ota files`, `ota file 1` and `ota image ridge29.bin`. The helper verifies the stored digest. Repeating the same upload resumes an active partial upload. Use `ota put status` or `ota put abort` if interrupted. Delete an obsolete image with `ota remove ridge29.bin`. The picker lists up to 32 files. Use simple names up to 25 characters on V4 or 48 on Wio, including `.bin`.

### Confirm an HSM installation

| Action | Wio Tracker L1 Pro | Heltec V4 OLED |
| --- | --- | --- |
| Next file | Tap down | Tap USER |
| Review image | Press center briefly | Hold USER for two seconds |
| Install | Hold center for two seconds | Release, then hold USER again |
| Back from review | Tap down or left | Tap USER |
| Stop | Hold down or left, or use `hsm cancel` | Use `hsm cancel` in picker or hold USER while running |
| Dismiss result | Tap down | Tap USER |

Read the role, contact, key prefix, file, board ID and size. Check `hsm state` during radio activity. The screen pauses to protect timing. For a direct V4 update, use `ota help`, `ota sender`, `ota target N`, `ota select ridge29.bin` and `ota send`. Use `ota companion` before HSM. Wio retains its direct sender menu.

## Set up the companion

### Contacts and access

Save the destination and candidate repeaters as MeshCore contacts. Check their identities. Mark trusted automatic relay candidates as favorites or assign individual admin overrides. The common password alone does not enroll every discovered contact. A target does not need to be a favorite.

Use the companion's local framed CLI. Commands in angle brackets require your own values. Do not type the brackets. Names are case sensitive. Quote names with spaces. A full 64-character hexadecimal public key resolves an ambiguous name.

~~~text
hsm admin default <common-password>
hsm admin set "North Peak" <override>
hsm admin set "Valley Sensor" <target-password>
hsm admin list
hsm freq 912,917,922
~~~

One common admin credential can cover the entire path including the target. Add only the overrides you need. Each password may contain up to 15 bytes. Use the example MHz values only where suitable for your radio and site.

### Select the channel pool

| Local command | Result |
| --- | --- |
| `hsm freq 912` | Single center. Every route uses HSM-1. |
| `hsm freq 912,917,922` | HSM-3 with three or more relays. Shorter paths use HSM-1. |

Supply exactly one or three distinct centers, in MHz, without spaces around commas. The first center also carries direct LoRaOTA. Keep centers at least 500 kHz apart and at least 500 kHz from the normal mesh channel on every node. This build accepts 902.250 through 927.750 MHz. The compiled range is a software limit.

### Check settings after restart

The companion saves the common credential, up to 24 overrides and the channel pool in ESP32 NVS or Wio internal LittleFS. Overrides follow public keys across renames. `hsm admin list 2` displays the second pair of overrides. It shows whether a credential is set without printing its value.

> Protect the companion and CLI history. This feature does not enable flash encryption. Use a trusted management connection. Do not include credentials in logs, release files or Git commits.

## Commission remote repeaters

Use the companion for remote setup. Every relay must already run HSM-capable repeater firmware and accept the companion's MeshCore admin login. A stock repeater cannot acquire HSM capabilities through a settings command.

### Inspect a site over MeshCore

Open the individual repeater's authenticated management CLI. Check its firmware and normal channel before changing settings.

~~~text
ver
board
get radio
get hsm
get hsm.freq page 1
get hsm.limits
~~~

If HSM is enabled, the pool contains every requested center and the session limit is adequate, return to the companion and start the update. No provisioning command is needed.

### Configure the selected path from the sender

On the companion, set the admin credentials and pool first. For unconfigured relays use the following sequence. The HSM password is separate from the MeshCore admin password. Choose a new HSM password of 1 to 63 bytes.

~~~text
hsm provision <new-HSM-password>
hsm route "Valley Sensor"
hsm state
hsm route page 1
hsm loraota "Valley Sensor"
~~~

Queued provisioning allows discovery to query a site before its HSM pool is enabled. Preview alone writes nothing. After you confirm the BIN, the companion sets the HSM password, replaces the pool and enables HSM on each selected relay. These changes persist. Continuous mode leaves the saved session and hourly limits unchanged.

### If provisioning stops partway

A successful write on one relay can survive failure on a later relay. Inspect each site before trying again. The queued password remains in RAM until successful provisioning, `hsm clear` or restart. Reboot the companion to discard a pending request while retaining saved credentials.

> Use `hsm provision` only for intentional configuration changes. Ordinary updates on enabled sites negotiate temporary allowances automatically. No local connection to a remote repeater is required.

## Find or specify the path

### Automatic discovery

The companion probes for direct repeaters, logs in to eligible contacts, requests surveys and retrieves paged neighbor records. A saved MeshCore path can prioritize queries. It does not establish a valid HSM route.

Intermediate repeater links must appear in both directions and be less than one hour old. The algorithm uses the weaker SNR and penalizes older observations. The search accepts up to 350 eligible candidates on ESP32 or 48 on Wio, with one to ten relays per path. Discovery estimates the route. Link training determines the speed.

The final relay must hear a fresh direct response with the requested target role and full public key. A sensor can be the destination without being a repeater neighbor. Its response cannot create a forwarding hop.

### Check the neighbor table

HSM repeaters store 150 direct repeater neighbors by default. Adjust `neighbours` in the `[hsm_repeater]` section of `hsm/platformio.ini` from 1 to 255 and rebuild. When full, a new direct neighbor replaces the one heard least recently. The CLI shows only a short list. HSM reads up to two fresh records per page. Use the repeater admin CLI and allow time for replies.

~~~text
neighbors
discover.neighbors
neighbors
~~~

Entries show the key prefix, age in seconds and SNR in quarter-dB units. Divide by four for dB. Relayed adverts do not establish direct neighbors.

### Enter a manual path

Use the companion CLI. List relays in RF order, starting with the one directly reachable from the companion. Keep the destination separate.

~~~text
hsm route clear
hsm hop Ridge1
hsm hop "North Peak"
hsm hop "RAK4631 West"
hsm route "Valley Sensor"
hsm route page 1
hsm route page 2
hsm loraota "Valley Sensor"
~~~

The first hop selects manual routing. Manual preview resolves contacts without testing reachability. Avoid loops. Each hop must be a distinct repeater. Use `hsm route clear` to restore automatic routing while retaining credentials and the frequency pool.

## Operate and monitor an update

### Read the preview

A page contains up to two nodes. This illustrative second page of a three-relay path ends at a sensor. The values are observations in dB.

~~~text
Auto HSM-3 2/2
3 RAK4631 West +8.00dB
4 OTA Valley Sensor +7.25dB
~~~

Automatic preview can take at least 15 seconds for the first listen plus 15 seconds for each reachable candidate, in addition to login and paging. A missing management reply can add 45 seconds. Use `hsm state` while waiting. Automatic update repeats discovery after preview.

### Choose a transfer from the sender menu

On the E290, E290 2W and Wio Tracker L1 Pro, the first four items are **Find receivers**, **HSM LoRaOTA**, **USB file transfer** and **Return to companion**. Legacy builds omit the HSM item. USB file transfer manages files on the local companion only.

Run `hsm route <target>` in companion mode first. After the preview succeeds, choose **HSM LoRaOTA** to restore the mesh radio and open the HSM workflow for that target. Automatic routing repeats discovery. Check the target and file before confirming. The existing `hsm loraota <target>` command also opens this workflow.

### Use the E290 controls

| Screen | USER on the left | BOOT on the right |
| --- | --- | --- |
| Files | Tap to open and inspect | Tap for next file |
| Confirmation | Hold to start update | Tap to return to files |
| Discovery or transfer | Watch progress | Hold to cancel |
| Result | Tap to dismiss early | A short press also dismisses |

Check the target name, role, key prefix, hop count, file, board ID and byte count. Keep the sender powered and reachable. The HSM picker operates in companion mode. The HSM menu item exits the direct sender automatically.

### Understand the stages

| Stage | What the companion is doing |
| --- | --- |
| Discover | Probing, logging in and comparing candidate paths. |
| Select file | Waiting for the local image and physical confirmation. |
| Budget or setup | Negotiating leases, staging the image, checking the digest and setting up the path. |
| LoRaOTA | Arming the target and giving the captured session to the last relay. |
| Transfer | Training, forwarding and receiving target acknowledgments. |
| Verify | Confirming completion and release along the path. |

`hsm state` reports the current target, stage, relay count, node and byte progress when available. During an update the companion queues the latest screen every two seconds on e-paper or every half second on OLED. A slow display may skip intermediate readings. Direct LoRaOTA uses the same background display task.

The four HSM controllers show the target, mode, hops, elapsed time, bytes and percentage. Byte counts include completed segments. During transfer, `L` is the local link speed level, `P` the scheduling period and `ext` the number of grant renewals. Retries count local HSM retransmissions for the current reservation. RX and SNR describe the local radio link when available. Use `hsm ota` on the last relay for its direct LoRaOTA statistics. A growing renewal count is normal on long uploads.

### Automatic return

After a successful direct LoRaOTA update, the companion resumes listening at SF7/BW250 on the transfer frequency. It returns to normal companion mode after 30 consecutive seconds without a recognized LoRaOTA beacon. A beacon from any supported receiver on that frequency restarts the timer, including one without a saved key. Leaving the result screen manually cancels the timer.

For HSM, the final relay handles the direct radio link. The companion stays on MeshCore after path release and dismisses a successful result after 30 seconds. Failed and cancelled jobs stay available for review.

> Success requires the final receiver acknowledgment and path release. Verify the running version after reboot. A progress counter at 100% alone does not confirm the installed version.

## Continuous mode and site limits

### How a grant works

The companion requests up to 180 seconds by default. The sender and each relay check their budget and cooldown. Each relay can shorten its offer to its saved `hsm.maxsession`. For example, offers of 180, 120 and 180 seconds yield one 120-second grant across all three relays.

A temporary allowance gives that authenticated image transfer a ceiling of 3,600 seconds per hour, even if the ordinary hourly settings are lower. An offer does not book airtime. The prepared plan is tied to the initiating admin. A scheduled grant is charged in full. The rolling charge remains after release, so later requests can still wait.

| Example output field | Meaning |
| --- | --- |
| `Continuous on` | The companion uses a single image session. |
| `lease 180 s` | Configured upper bound for a grant. |
| `grant 120 s` | Duration agreed on the current or most recent attempt. |
| `renewals 17` | Extensions booked by the local sender for the transfer. |

### Renewal and shutdown

During the final 20 seconds of a grant, each node checks for committed target progress since the prior grant. Progress must be at most three scheduling periods old. Queued bytes and HSM retransmissions do not count. A healthy path renews without a fresh login or retraining.

A lost controller, expired lease, stalled path or cancellation ends the transfer. Remote nodes release when they detect the failure or their lease expires. A plan that never launches expires after 30 minutes. Reboot clears temporary state.

### When to use segmented transfers

Use `hsm continuous off` for an older streaming route or to test segmented behavior. `hsm continuous on` restores continuous mode. The switch is in RAM and resets to on at startup. The companion never silently downgrades an incompatible path.

Segmented defaults are 180 seconds and 8,192 bytes per reservation. Nonfinal segments round down to whole 224-byte blocks. Budget and cooldown waits can dominate a large update. Set `hsm limits 180 8192` to restore those values. In continuous mode only the lease value applies.

> The temporary exception affects hourly limits. It leaves the radio health checks, allowed channels, mesh service floor and individual lease cap in force.

## Cancel, recover and retry

### Stop an active job

Hold BOOT or issue `hsm cancel` on the companion. A remote repeater can be off the mesh channel during a data window. Allow the nodes to detect the missing controller, restore their radios and return to normal mesh operation. Cancellation cannot undo bytes already written.

### Decide whether another transfer is needed

| Observation | Action |
| --- | --- |
| Complete or uncertain final acknowledgment | Reconnect to the target. Check `ver` before trying another installation. |
| Setup failed before target login | Correct the reported relay or configuration. Start a normal update. |
| Target is back on MeshCore | Start a new `hsm loraota` command for the same contact. |
| Target remains in the captured LoRaOTA session | Keep the companion powered. Dismiss the result, then use the retry command below. |
| No response on either channel | Check power, route, frequency and recovery state. Do not assume the old image booted. |

### Reuse a captured session

~~~text
hsm loraota retry "Valley Sensor"
~~~

Select the identical application BIN and confirm again. The companion reuses the stored route and target session without another discovery or target login. Keep the original first frequency. The retry starts at byte zero. It is not a resume from the displayed byte count.

The captured session is held only in companion RAM. Success, `hsm clear` or reboot erases it. A paused last-hop segmented session expires after three hours. The destination can have its own shorter timeout or recovery behavior. Do not wait unnecessarily.

### If a relay becomes unreachable

On an automatic route without queued provisioning the companion can try one alternate during setup. After arming, an alternate requires the same target session and frequency, with no HSM image data transmitted. Once data starts, the route stays fixed. Manual paths have no automatic alternate.

> Preserve the first error, target identity, chosen BIN, version and last acknowledged offset. Do not include passwords or the LoRaOTA session key in a support report.

## Troubleshooting by symptom

| Symptom | Check or action |
| --- | --- |
| `ERR return to companion mode` | Exit the direct sender or wait for its mode transition. Use the companion CLI over BLE or Wi-Fi. |
| `ERR set hsm freq first` | Save one or three centers with `hsm freq`. Check channel spacing. |
| Unknown or ambiguous name | Check case and quotes. Save the contact or use its full 64-digit public key. |
| XIAO S3 WIO returns `Unknown command` for `start loraota` | Some 2.8.2 images lacked the receiver. On an 8 MB dual-slot repeater, use `start ota` within Wi-Fi range to install the correct BIN. Check `loraota status` for `slots=ok`. |
| No eligible relays | Check favorites and overrides. Wio accepts 48 eligible relays. Narrow the list or specify hops manually. |
| No eligible HSM path | Check reciprocal neighbors, fresh direct target response, HSM enablement, admin access and pool membership. Try a known manual path. |
| Waiting at budget | Read `get hsm.limits` on the affected site. A cooldown or a previous charge can delay the next attempt. |
| Temporary allowance rejected | Check every relay version and admin login. A maximum lease below 60 seconds cannot be used. Upgrade older relays or explicitly use segmented mode. |
| `No local BIN files` | Check that the companion has local access to the image store, valid filenames and a regular BIN in its root. |
| `Selected BIN changed` | Reselect a verified file. The image changed between inspection and staging. |
| `ERR busy` or low battery | Allow competing jobs to finish. Check the relay power supply and radio health. |
| Transfer stops after training | Confirm direct RF reachability of the target, matching board and first frequency. Consider a longer initial grant for a long path. |
| `Incomplete release` | Query the last relay with `hsm ota` and check the target's running version before retrying. |
| `ERR no matching HSM session` | Check the target identity and first center. If the target is on MeshCore, start a new job. |

### Isolate a weak link

Preview the path and query each end of the suspect link. If no recent reciprocal observation exists, refresh discovery. Compare an alternate manual route before committing an image. A noise survey measures one receiver at one location. Good readings there do not prove the reverse link.

> A step number in an error is an internal controller state. Use the node number and accompanying error text to identify the failed operation.

## Companion command reference

All four HSM controllers accept these commands. Replace bracketed values. Square brackets mark optional arguments. Run one command at a time. Wait for idle before changing settings.

| Command | Effect and persistence |
| --- | --- |
| `hsm admin default [password]` | Save the common password. Omit it to use admin ACL login by default. |
| `hsm admin set <name> [password]` | Save a keyed override. Omit the password to require ACL login for this node. |
| `hsm admin remove <name>` | Delete that override and restore default handling. |
| `hsm admin list [page]` | Show the default status and two overrides per page. |
| `hsm freq <MHz-list>` | Save one or three comma-separated centers. |
| `hsm route <target>` | Preview the path without arming the target. |
| `hsm route page <n>` | Inspect up to two nodes on a completed route. Pages start at 1. |
| `hsm hop <repeater>` | Append one named manual relay in RAM. Credentials are separate. |
| `hsm route clear` | Remove the manual path and return to automatic routing. |
| `hsm loraota <target>` | Start a new application update. Confirm on the companion. |
| `hsm loraota retry <target>` | Reuse a captured target session and route with the same BIN. |
| `hsm continuous [on or off]` | Query the current mode or select a mode in RAM. Enter either `on` or `off`. |
| `hsm limits <seconds> <bytes>` | Request 60 to 3,600 seconds. Set segmented part size from 224 to 3,342,336 bytes. |
| `hsm allowance <seconds>` | Segmented budget. Must cover one lease, up to 3,600 seconds. |
| `hsm provision <password>` | Queue persistent relay configuration for a confirmed job. |
| `hsm state` | Read progress, route status or result. |
| `hsm cancel` | Stop a pending or active job. |
| `hsm clear` | Clear saved companion HSM settings, manual route, queued provisioning and retry data. |

> `hsm clear` leaves remote settings and legacy direct sessions intact. With segmented mode, combining `hsm provision` and `hsm allowance` also writes the lease and both hourly limits to the selected relays. The retired `hsm send` command has no target-selection function.

## Repeater command reference

Send these commands from an authenticated MeshCore admin session to the individual relay. Read settings before changing them. Most changes require the relay to be idle.

| Command or example | Purpose |
| --- | --- |
| `ver` and `board` | Verify application version and hardware. |
| `get hsm` | Read enablement, pool size, revision, flags and service floors. During a transfer this may show live state. |
| `get hsm.freq page 1` | Read the ordered pool. Use later pages as needed. |
| `get hsm.limits` | Read session, hourly, login and cooldown settings in seconds. |
| `neighbors` | Show a compact list of recent direct neighbors. |
| `discover.neighbors` | Send a discovery request without options. |
| `hsm state` and `hsm stats` | Inspect the relay session, progress, queue, link levels, retries and signal measurements. |
| `hsm ota` | On the last relay, inspect direct OTA progress and retries. |
| `set hsm.password <value>` | Store a password verifier before enabling participation. Use a separate site secret. |
| `set hsm.freq 912,917,922` | Replace the local pool of up to 51 centers. `clear` empties it. |
| `set hsm.freq1 912` | Set fixed entries 1 through 3 in order. `set hsm.freq+ 924` appends one center. |
| `set hsm.enable on` | Enable HSM. Use `off` to disable participation and keep the pool. |
| `set hsm.maxsession 180` | Per-grant maximum. Site limits accept 1 to 3,600 seconds. |
| `set hsm.maxhour 600` | Default ordinary hourly ceiling in seconds. |
| `set hsm.maxuser 300` | Default ordinary per-user ceiling. Temporary operation is described under site limits. |
| `set hsm.cooldown 60` | Delay between reservations. Range 0 to 86,400 seconds. |
| `set hsm.critical on` | Apply the higher of the normal and critical service floors. |
| `set hsm.service.min 1` | Minimum mesh seconds per period, 1 to 5. `set hsm.critical.min 3` sets the critical floor. |

The stored `hsm.auto` and `hsm.gfsk` flags do not select automatic paths or activate GFSK in the live HSMv1 transfer. The companion chooses the route. The repeater also stores `hsm.login.timeout` separately from the transfer lease.

## Survey the radio channels

### Take a manual snapshot

Use an idle HSM repeater's remote admin CLI. These commands illustrate a single-center survey. Wait for completion before reading results.

~~~text
get radio
scan noise 912 912 1
get noise.status
get noise manual 912
get radio
~~~

For a wider survey use `scan noise 902.5 927.5 0.5`. Arguments are first center, last center and step in MHz. Both ends are included. The step must divide the range exactly, with at most 51 centers. Read `get noise` and `get noise page 2` for ranked results.

The radio temporarily leaves the normal mesh channel. A 51-center snapshot takes at least 5.1 seconds plus settling and retuning. The remote reply is sent first. `scan noise cancel` can only work when the receiver can hear the command. Verify normal communication afterward.

### Collect background observations

~~~text
set noise.range 902.5 927.5 0.5
set noise.background on
get noise.status
get noise background page 1
get noise background 912
set noise.background off
set noise.range clear
~~~

Background surveys default to off. An empty range uses the HSM pool. The scanner visits one center about every 9 to 11 seconds when conditions allow. A full grid needs about 34 minutes for four visits per center without interruptions. Low power, traffic or a reservation can postpone sampling.

### Interpret the measurements

| Reading | How to use it |
| --- | --- |
| P10, P50, P95 | Low, median and high noise levels in dBm. Compare P95 at both ends of the link. |
| Busy | Fraction above P10 plus 6 dB. Lower is preferable for similar noise floors. |
| Age and samples | Check sample depth and freshness. Data older than 30 minutes is stale and expires after two hours. |
| RX-only | A surveyed center outside the configured transfer pool. |

> A scan never updates the transfer pool. Compare measurements at relevant relays before changing centers. Keep the normal MeshCore channel clear of the HSM pool.

## How the data moves

### One image, two radio exchanges

The ESP32 controllers stage the image in PSRAM. Wio reads large images from QSPI through an 8 KiB buffer. Each companion inspects the image and rechecks the continuous transfer SHA-256 before arming the destination. An allocation or read failure stops setup. Management exchanges use the normal MeshCore network.

The controller distributes per-link session material, then invokes `start loraota <MHz> 600` on the target. The last relay receives the captured target session. The 600-second receiver request is separate from the HSM lease. Do not issue a second manual start during this process.

HSM moves 200-byte payloads through the chain. The last relay reassembles a byte stream and supplies 224-byte LoRaOTA blocks with a shorter final block if needed. The target uses its existing receiver. The last relay withholds the final block until the required digest checks succeed.

### Buffering and flow control

| Resource | RAK4631 | E290 and E290 2W |
| --- | --- | --- |
| Forwarding payload | 48 slots, 9,600 bytes | 80 slots, 16,000 bytes |
| Last-relay ring | 16 KiB SRAM | 64 KiB PSRAM, 8 KiB fallback |
| Outstanding frames | Up to eight per link | Up to eight per link |

The last relay advertises available space. Only target-acknowledged bytes free space in its ring. Slower downstream links reduce upstream intake. A relay never needs the complete firmware file.

### Timing and adaptation

The scheduler uses ten-second periods. It reserves normal mesh service, then coordinates control, training, forwarding and a separate interval for direct OTA. Training can span multiple periods. Each data period requests 350 ms plus 50 ms per queued 224-byte block for direct OTA, capped at 3.15 seconds and reduced when needed to preserve service.

The live LoRa profiles are SF7/250, SF6/250, SF5/250 and SF5/500, with bandwidths in kHz. The existing adaptive algorithm uses fast start, five retry events to trigger a downshift and 20 clean DATA acknowledgments for a later LoRa upshift. Each link adapts independently.

> A faster final radio link cannot create data that the upstream chain has yet to deliver. Larger buffers absorb bursts. They do not eliminate airtime limits.

## Plan transfer time

These estimates use a 1,000,000-byte image and include simulated discovery, setup, training, streaming and release. They are useful for scheduling a bench test. They are not field measurements.

| HSM relays | One center | Three centers configured | Added DATA loss |
| --- | --- | --- | --- |
| 1 | 19 min | 19 min | 19 min |
| 2 | 34 min | 34 min | 35 min |
| 3 | 50 min | 36 min | 37 min |
| 5 | 91 min | 41 min | 53 to 61 min |
| 10 | 259 min | 112 min | 125 to 129 min |

The target is one further direct link. At one or two relays the companion selects HSM-1 even if three centers are configured. The added-loss runs use the preferred mode and drop every hundredth HSM DATA transmission across the chain. The range reflects different relay buffer configurations.

### What affects the estimate

The model assumes one chain of eligible relays, a light mesh with a one-second service floor, successful fast training and one lost direct DATA acknowledgment. It simulates radio timing, management replies, target flash and clocks. It excludes manual file selection, field provisioning delays and reboot time.

Additional candidates increase discovery time. Lost control traffic can abort a session. A retry from zero can consume nearly another full transfer. Stronger service guarantees for ordinary mesh traffic leave less time for firmware.

The ten-relay temporary-allowance simulation took about 112 minutes and used 35 renewals. These renewals kept one target session open. A separate file-backed test moved a 1,306,896-byte application over ten relays in about 145 simulated minutes with 46 renewals. It did not measure physical flash latency.

### Plan the first site trial

Start with a known target, one healthy relay and an independently recoverable device. Record the application size, frequencies, route, time to first byte, duration, renewals and final version. Repeat with three relays before attempting a long path. Check ordinary mesh traffic during transfer and again after radio restoration.

> At five relays the simulated three-center route saved roughly 50 minutes over one center. Choose the path using actual link quality and channel conditions. A weak extra center can erase that advantage.

## Build and verify the firmware

### Release identifiers

| Device | Expected output from `ver` |
| --- | --- |
| HSM repeater | `v1.19.0-HSMv1-v2.9.2` |
| HSM companion | `v1.19.0-hsm-v3.8` |
| Legacy repeater or XIAO S3 WIO sensor | `v1.19.0-LoraOTA-v2.8.3` |
| RAK4631 sensor | `v1.19.0-RAK4631-Sensor-IO-v2.8.3` |

The Makefile and firmware read release numbers from `src/helpers/FirmwareVersions.h`. See [the permanent release workflow](firmware-releases.md). Both legacy XIAO S3 WIO roles now select the receiver when built through Make. For direct PlatformIO builds use `Xiao_S3_WIO_repeater_loraota` or `Xiao_S3_WIO_sensor_loraota`.

### Build targets

~~~bash
make check-loraota
make release-list-combined
~~~

Of 126 HSM repeater configurations, 51 accept LoRaOTA updates and 75 support relaying only. Each receiver has a matching legacy build. The HSM set also includes six companions. Build individual targets by name.

~~~bash
make Xiao_nrf52_hsm_repeater
make SenseCap_Solar_hsm_repeater
make Xiao_S3_WIO_hsm_repeater
~~~

| Group | Output |
| --- | --- |
| RAK4631, RAK3401, SenseCAP Solar, XIAO nRF52 and ProMicro E22 900M33S | DFU ZIP plus application BIN. The extended set includes RAK4631 GPS power, both RS232 bridges and Ethernet. |
| E290, E290 2W, XIAO S3 WIO and [additional S3 boards](LoRaOTA-receiver-ports.md) including Heltec V3 and V4 | ESP32 application BIN with LoRaOTA receiver. |
| Remaining 75 HSM repeaters | Relay builds with DFU ZIP on nRF52 or BIN on ESP32. No LoRaOTA receiver. |
| E290, E290 2W, Heltec V4 and Wio Tracker L1 Pro companions | Full OTA controllers. |
| T-Echo Card and ThinkNode M1 companions | BLE ZIP without an HSM OTA controller. |

The combined release includes 51 legacy repeater and two legacy sensor builds. Check `build-manifest.json` for the exact environment and filename before choosing an image.

> The combined build produces 204 firmware files. The core selection produces 39, including ten legacy repeater builds and two legacy sensors. Each combined release also carries one user guide.

## Validation and release checklist

### Reproduce the checks

Run from the source root. The board simulation uses the rweather Crypto 0.4.0 library. If PlatformIO stores it elsewhere, set `BOARD_CRYPTO` to its absolute directory. Use a C++11 compiler, Make, Python 3 and the OpenSSL development library.

~~~bash
make -C hsm/tests check
make -C hsm/tests board-check
HSM_BENCH_HOPS=5 hsm/tests/board-test
HSM_BENCH_HOPS=5 HSM_LOSS_EVERY=100 hsm/tests/board-test
HSM_BENCH_HOPS=5 HSM_BENCH_SINGLE_FREQ=1 hsm/tests/board-test
make -C hsm/tests file-check
python3 -B tests/firmware_release/test_release.py
~~~

Set `HSM_TEST_BIN` to an absolute E290 application BIN path to exercise a real image. Set `HSM_NO_PSRAM=1` to exercise the last relay's fallback. The file-check target tests TCP framing and rebuilds the simulator for a flash-backed sender. Simulated radios, time and storage replace hardware. A green result validates software behavior under those assumptions.

### Acceptance checks for physical radios

| Check | Evidence to record |
| --- | --- |
| Baseline | Hardware, versions, image digest, battery level, normal mesh channel and login. |
| One relay | Matching target and BIN, positive acknowledgment, successful reboot and fresh `ver`. |
| Temporary policy | Compare `get hsm.limits` before and after a job. Check that ordinary traffic resumes. |
| Multiple relays | Preview both directions, verify the OTA endpoint, watch grant renewals and time the installation. |
| Interruption | On a recoverable bench target, cancel and check radio restoration. Test recovery before unattended deployment. |
| Legacy regression | Confirm a direct LoRaOTA update and a segmented HSM transfer still work. |

### Publish the matching source

From `MeshCore-git`, use `bash ../HSMv1-Release-v6.sh` with each action in order. Run `sync`, `build`, `check`, `push` and `publish`. Stop on any error. The script checks the draft downloads before making the release public.

> Release tag `meshcore-v1.19-hsm-2.9.2`. Retain the requested status **HSM v1 , untested.** until physical testing is recorded. Never move a published tag to a different build.
