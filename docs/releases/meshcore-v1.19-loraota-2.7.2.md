## MeshCore v1.19.0 with LoRa OTA

This is the first combined application release on upstream MeshCore v1.19.0
(`a2921870`). The receiver feature version remains **v2.7.2** and the companion
version remains **v3.6**. The new v1.19 release tag distinguishes these builds
from the v1.18 release even where companion filenames are unchanged.

- Reliable CLI replies and acknowledgments work with v1.19's stricter text
  validation. Retransmitted replies are acknowledged without displaying them twice.
- The E290, ThinkNode M1 and Wio companion UIs are integrated with the new shared
  UI. XIAO S3 sensor/repeater builds retain expansion OLED and Grove relay support:
  the relay starts OFF, and startup does not wait for a USB connection.
- The ProMicro E22 battery guard defaults to OFF until enabled via CLI. A missing
  external INA warns without blocking boot. The ProMicro build was tested
  separately; it is not one of the downloadable images in this release.
- The combined release includes 13 application targets. The checked-in
  integration notes describe the build and host tests. Physical radio, display
  and battery behavior have not been validated on hardware in this build.

Use the asset for your exact board and role. ESP32 BINs are application-slot
images. Use a matching nRF52 DFU ZIP for DFU or the matching extracted receiver
BIN for LoRa OTA. There are no bootloader images or bootloader changes in this
application release.
