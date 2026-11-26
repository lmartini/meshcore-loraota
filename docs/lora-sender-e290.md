# Legacy E290 dedicated sender

The sensor-based `Heltec_E290_lora_ota_sender` and `_8MB` environments remain in
the tree for the original dedicated-transmitter workflow. They do not provide
normal companion operation. They are distinct from the recommended current
[companion sender builds](e290-companion-ota.md).

Do not flash the dedicated sender expecting Wi-Fi companion configuration or the
current `ota ...` companion CLI. Its USB commands include `session`, `status`,
`cancel` and `usb`; its session-file workflow and storage layout differ.

For new installations use the companion guide and the [fork guide](fork-guide.md).
The historical fixed-SF5/BW500 instructions formerly on this page are withdrawn:
they do not describe the current adaptive companion/receiver pairing. If retaining
an older dedicated sender, verify its transport and paired receiver directly;
it is not listed as a validated current release combination by this document.
