// bridge.h: logger-side client of the time link (master). Spec: docs/PROTOCOL.md section 1.
// All calls block, with timeouts. Use them from setup() or from commands that may block (RTC, SYNC).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "timelink_protocol.h"

enum BridgeState { BRIDGE_NO_BRIDGE = 0, BRIDGE_NO_RTC, BRIDGE_RTC_OK };
const char* bridge_state_name(BridgeState s);

struct BridgeTime {
  char iso[TL_ISO_S_LEN + 1];   // the DS3231 second, "YYYY-MM-DDTHH:MM:SSZ"
  bool osf;                     // oscillator-stop flag: time is NOT trustworthy
  int64_t epoch;                // iso as Unix seconds
  int64_t edge_us;              // esp_timer time of the second boundary the reply marks
};

void bridge_begin(int rx, int tx, int pwr);    // UART on rx/tx (+ alt-map power pin if not GPIO12). Molex power: molexpwr.h. Waits nothing.
int  bridge_coproc_ati(char* reply, size_t sz);  // GPIO15 HIGH, UART2 13/14, "ATI", 1 s. Returns devtype (0 = none); blocks ~1 s
void bridge_pins(int* rx, int* tx);            // pins currently in use
uint32_t bridge_rx_bytes();                    // raw bytes seen on the bridge RX since the last detect/probe start
size_t bridge_rx_first(char* hex, size_t sz);  // first captured bytes as hex ("" if none)
BridgeState bridge_detect(int devtype);        // chosen map, then the other; leaves the working map (or the last tried) set
// Raw probe: re-init on rx/tx, send PING 3x 300 ms apart, collect bytes. ascii gets the printable form.
void bridge_probe_raw(int rx, int tx, char* hex, size_t hexsz, char* ascii, size_t asciisz);
BridgeState bridge_ping();                     // retries per protocol; call TL_POWERUP_WAIT_MS after begin
BridgeState bridge_state();
const char* bridge_fw();                       // fw version from the PONG ("" if none)
const char* bridge_last_error();               // short reason for the last failed call
bool bridge_get(BridgeTime* out);              // GET on the seconds edge, with retries
bool bridge_set_next_second();                 // SET aligned to the system clock's next second edge, with retries

// ---- Background (non-blocking) layer: call bridge_bg_poll() every loop() pass ----
void bridge_bg_poll();                  // drain RX, assemble lines, handle $HB and the background PONG. Never prints.
void bridge_bg_ping_send();             // send a PING now; the PONG is looked for within 300 ms by bridge_bg_poll()
bool bridge_bg_ping_pending();
int  bridge_bg_ping_result();           // consumes: 0 = none yet, 1 = PONG, 2 = miss (timeout)
bool bridge_bg_take_hb();               // consumes: true if a valid $HB arrived
void bridge_bg_quiet_hb(uint32_t ms);   // clear the HB flag and ignore HBs for ms
void bridge_mark_detached();            // state -> NO_BRIDGE
