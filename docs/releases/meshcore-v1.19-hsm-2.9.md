## HSM v1 , untested.

MeshCore v1.19.0 • HSMv1 repeater 2.9 • HSM companion 3.8

Hardware and over-the-air behavior remain unverified. Begin with a recoverable bench target.

- Stream a local application BIN from an E290, E290 2W, Wio Tracker L1 Pro or Heltec V4 OLED companion through one to ten HSM relays to an existing LoRaOTA repeater or sensor.
- Use automatic neighbor-based routing or a manual path by contact name. Verify the device marked `OTA` before confirming.
- Continuous transfers negotiate temporary hourly allowances by default. The normal update leaves saved relay limits intact. Use `hsm continuous off` for segmented operation.
- RAK4631, E290 and E290 2W repeaters can all serve as the final relay. Update the companion and all participating relays. The target continues to use its existing LoRaOTA receiver and speed policy.

This release contains HSM applications only. Wio supports verified BLE image upload and buffered reads from QSPI, with 48 eligible discovery candidates. Heltec V4 supports verified Wi-Fi image upload and PSRAM staging. Choose the exact hardware variant and application role.

[Read the HSMv1 user guide](https://github.com/lmartini/meshcore-loraota/blob/meshcore-v1.19-hsm-2.9/docs/HSMv1.md)
