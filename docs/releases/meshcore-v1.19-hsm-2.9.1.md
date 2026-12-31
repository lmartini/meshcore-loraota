## HSMv1 repeater 2.9.1 and companion 3.8

**HSM v1 , untested.** Validate on accessible hardware before field deployment.

The full selection covers 126 repeater configurations and six companion configurations. See the asset table for the exact builds included. Bridge, display, GPS and logging variants have distinct images. The six companions retain their previous roles and version. The LoRaOTA wire protocol and adaptive speed algorithm are unchanged.

### Select an image

- Use the exact hardware and role in the filename. **XIAO nRF52 and SenseCAP Solar share board ID 52840.** The OTA ID cannot distinguish their hardware.
- RAK4631 including GPS power, RAK3401, XIAO nRF52, SenseCAP Solar and ProMicro E22 900M33S provide a DFU ZIP and a BIN for the matching LoRaOTA bootloader.
- Standard E290, E290 2W and XIAO S3 WIO repeaters provide an ESP32 application BIN for their respective OTA layouts.
- Remaining builds support HSM relay operation only. A relay can perform the final transfer to a separate compatible target without accepting a LoRaOTA update itself.
- Use a full controller on E290, E290 2W, Wio Tracker L1 Pro or Heltec V4 OLED to send an image. T-Echo Card and ThinkNode M1 companions do not have the HSM OTA controller.

HSM repeaters now keep 150 direct repeater neighbors by default. The least recently heard entry is replaced when the table fills. The compile-time range is 1 to 255. The separate companion search limits still apply.

No bootloader, factory image or sensor firmware is included. See [the user guide](https://github.com/lmartini/meshcore-loraota/blob/meshcore-v1.19-hsm-2.9.1/docs/HSMv1.md) for setup, routing and recovery.
