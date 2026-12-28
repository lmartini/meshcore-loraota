## MeshCore v1.19.0 — Companion 3.7.2

The on-device discovery screen requests direct replies from repeaters.
It matches the current scan and checks the full public key to avoid repeated
entries and ambiguous names. It ignores stale, relayed and prefix-only replies.

The scan accepts replies for 15 seconds. Results show RSSI and the outgoing
and incoming SNR in that order. Leaving the screen clears the list. Results
expire after 60 seconds and a new scan can start after five seconds.

This change applies to builds with the updated discovery screen enabled.
Serial and BLE control messages are unchanged. The CLI reports
`v1.19.0-LoraOTA-v3.7.2` and device info reports `v1.19-LoraOTA-3.7.2`.
