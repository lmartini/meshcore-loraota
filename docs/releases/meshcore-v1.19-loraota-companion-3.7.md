## MeshCore v1.19.0 companion 3.7

This release contains six companion builds only. No repeater, sensor or
bootloader update is needed for this fix.

### LoRa OTA senders

When all eight saved receiver slots are occupied, capturing a key for a new
receiver replaces the first-added entry. The companion reports the name of
the removed receiver. Arming an existing receiver updates its key in place.
Saved entries keep their order across reboot; no settings reset is required.

If an interrupted transfer still needs its original key, export that session
before it is replaced. Check `ota targets` again after adding a receiver:
the remaining entries move up one position.

This change applies to E290, E290 2W, Wio Tracker L1 Pro, T-Echo Card and
ThinkNode M1 OTA senders. The Heltec V4 Wi-Fi companion is also built with
the new version label.

The companion CLI reports `v1.19.0-LoraOTA-v3.7`. Device info reports
`v1.19.0-LoraOTA-3.7` so the release fits the protocol's version field.
