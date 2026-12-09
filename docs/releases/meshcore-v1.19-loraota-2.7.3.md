## MeshCore v1.19.0 / LoRa OTA 2.7.3

- Fixes SenseCAP Solar repeaters returning to LoRa OTA recovery after a successful upload. The status LED now preserves the nRF52 application's trial confirmation, watchdog service and radio transmit hooks. The Solar fix was tested on hardware before the release version bump.
- Repeater and sensor firmware now report v2.7.3 in their management CLI. The RAK4631 Sensor IO build retains its device-specific version prefix.
- Full application release: all 14 Makefile targets, including the companions (companion version label v3.6; use the new assets to recognize the ProMicro). The ProMicro E22-900M33S requires its dedicated bootloader and an updated OTA sender. Existing supported targets do not require a new bootloader. Use the board-specific application BIN for LoRa OTA and the application ZIP for nRF52 DFU.
