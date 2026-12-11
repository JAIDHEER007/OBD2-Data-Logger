# TODO

## Power / resets (found 2026-12-10, logger 1.2.0 + bridge 1.1.0, ONE+ on PC USB)
Symptom: at runtime (WiFi connected), switching the bridge on (hot-plug probe or plug-in) and some Molex unplugs make the ONE+ drop off USB and reboot. Power-on at boot (WiFi not started yet) has never reset it. The USB link itself drops, so the PC's USB 5 V sags (USB 5 V → diode D8 → AMS1117 3.3 V, which needs about 4.4 V in; WiFi TX peaks plus the C3 booting can exceed a PC port's ~500 mA). In the car the ONE+ runs from its 12 V buck, so this may be bench-only.
- [ ] Print the reset reason at boot (`esp_reset_reason()`: brownout, power-on, watchdog...) and include it in `STATUS ready` to confirm the diagnosis.
- [ ] Re-test hot-plug with the ONE+ on a powered USB hub or a 2 A port, and on 12 V (OBD port / bench supply).
- [ ] If resets remain with good power: lower the WiFi TX power (NTP doesn't need 20 dBm), and/or switch the bridge on only while WiFi is idle.
- [ ] Consider WiFi off between NTP syncs (saves power in the car too).
- [ ] Hardware option when parts are available: a 1–2 Ω series resistor or a soft-start load switch in the Molex 5 V line.

## Time accuracy
- [x] Multi-sample NTP (logger 1.3.0, 2026-12-10): 8 samples across 4 servers, minimum-delay sample wins. Key test vs PC (chrony, 0.2 ms off): +1.25 ms and −0.97 ms mean over two boots, stddev ≤ 0.44 ms (was −12…−126 ms).
- [ ] Key-test report: record the PC's own NTP offset automatically (e.g. `chronyc tracking` / `timedatectl timesync-status`), so logger−PC differences can be split into logger error and PC error.

## Later stages
- [ ] OBD: port FreematicsPlus (written for Arduino core 2.x) to core 4.0, or use the co-processor protocol directly.
- [ ] Co-processor didn't answer `ATI` at 115200 on UART2 (GPIO13/14): investigate before OBD work.
- [ ] Detach detection only happens through health pings (~6–7 s); fine for now.
