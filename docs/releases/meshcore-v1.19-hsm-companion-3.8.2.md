## HSM companion 3.8.2

- Transfer screens refresh in the background. Slow panels skip stale progress
  frames so the sender can keep servicing the radio.
- E290, E290 2W, Wio Tracker L1 Pro and Heltec V4 show live HSM progress.
  ThinkNode M1 and T-Echo Card show direct LoRaOTA progress only.
- Find, HSM, USB and Return lead the sender menu where supported.
- After a successful direct transfer, the companion returns to MeshCore after
  30 seconds without a valid receiver beacon. Each beacon restarts the timer.
  HSM restores MeshCore on path release and clears a successful result after
  30 seconds. Failed and cancelled transfers stay on screen.
- Only HSM companion images are included. HSM repeaters remain at 2.9.3,
  legacy LoRaOTA receivers at 2.8.4 and legacy companions at 3.7.2.
- HSM v1 , untested. LoRaOTA framing and adaptive speed control are unchanged.
