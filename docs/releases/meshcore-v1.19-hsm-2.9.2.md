## HSMv1 2.9.2 and LoRaOTA 2.8.3

**HSM v1 , untested.** Confirm operation on accessible hardware first.

- The HSM repeater reports `v1.19.0-HSMv1-v2.9.2`. The HSM companion remains at `v1.19.0-hsm-v3.8`.
- Legacy receiver builds report `v1.19.0-LoraOTA-v2.8.3`. RAK4631 Sensor IO reports `v1.19.0-RAK4631-Sensor-IO-v2.8.3`.
- XIAO S3 WIO repeater and sensor Make targets now select the LoRaOTA receiver. Check the role in the filename. Both roles use board ID 3233 and require the 8 MB dual-slot layout.
- A repeater running a 2.8.2 image that rejects `start loraota` needs an existing alternative updater for its first repair. With a compatible partition layout, use `start ota` within Wi-Fi range. Check `loraota status` for `slots=ok` after reboot.
- Builds check receiver markers, board IDs, flash layouts and command strings. The HSM relay-only targets remain relay-only. No changes to LoRaOTA framing or adaptive speed control.
- The XIAO nRF52 build uses the hard-float BSEC library. The standalone RAK3401 sensor keeps the RAK13001 relay disabled because WB_IO4 resets the radio.

The manifest lists the firmware included in this release. The legacy set includes eight repeaters and two sensors. Use the matching application BIN for a LoRaOTA transfer. Bootloaders are separate.
