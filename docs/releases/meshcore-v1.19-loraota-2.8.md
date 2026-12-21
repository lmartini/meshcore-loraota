## MeshCore v1.19.0 — LoRa OTA 2.8

- Adds repeater images for Heltec Vision Master E290 (ID 2900) and E290 2W
  with the E22-900M33S (ID 2902). Choose the image for the fitted radio.
- Both repeaters support RCLI, environmental telemetry, INA and BME diagnostics,
  and persistent battery protection with CPU or INA3221 voltage sensing.
- Includes updated LoRa OTA senders. Use the companion image from this release
  for E290 targets, even if your installed companion also reports v3.7.
- The RAK4631 Sensor IO image now reports v2.8 to match its release filename.

For an initial E290 repeater installation, use PlatformIO over USB with the
correct 16 MB partition layout. Check that the loraota status command reports
slots=ok before using direct updates. See docs/e290-repeater.md in this tag.
