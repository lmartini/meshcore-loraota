## MeshCore v1.19.0 — LoRa OTA 2.8.2

A repeater now recognizes a direct advert even when a relayed copy arrived
first. It checks the signature again and records the direct signal without
forwarding the duplicate. A relayed copy alone cannot add a neighbor, refresh
its direct reception time or replace its SNR.

The repeater remembers up to 16 recent adverts for 60 seconds. The change
applies when neighbor tracking is enabled. Existing packet formats and
forwarding rules are unchanged.

This release retains the ProMicro E22 reboot fix from 2.8.1 and includes
companion 3.7.2. The RAK4631 Sensor IO version is
`v1.19.0-RAK4631-Sensor-IO-v2.8.2`.
