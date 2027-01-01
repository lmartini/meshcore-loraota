## HSM v1 , untested.

HSM repeaters report 2.9.3, HSM companions report 3.8.1 and legacy LoRaOTA receivers report 2.8.4.

- Startup screens show the product release. Narrow displays prioritize the local version number.
- E290 companion discovery keeps signal values inside the display.
- E290 and E290 2W repeaters show the latest CLI replies beneath the configured name. This includes ESP-NOW bridges.
- **E-paper retains unredacted replies, including passwords and OTA keys, even after power is removed.**
- The permanent release launcher supports parallel builds, version updates and verified publication to the personal fork.

The OTA wire protocol and adaptive speed policy are unchanged. These application images have not been field-tested.
