## MeshCore v1.19.0 — LoRa OTA 2.8.1

This patch fixes software restarts on the ProMicro E22-900M33S repeater.

- The board holds the radio in reset during reboot and battery checks. If the
  radio fails to start, it retries twice at one-second intervals before
  returning to the usual 30-minute retry cycle.
- With INA protection enabled and no saved lock, a software reset alone uses
  the running shutdown threshold. Three low samples 250 ms apart set the lock.
  Cold starts and saved recovery locks retain their existing voltage checks.

This full release includes companion 3.7.1. Existing 2.8 installations on
other boards need no update for the ProMicro fix. The RAK4631 Sensor IO
image reports `v1.19.0-RAK4631-Sensor-IO-v2.8.1`.
