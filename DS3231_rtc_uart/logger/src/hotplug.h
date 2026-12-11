// hotplug.h: bridge hot-plug detection and the attach procedure. Spec: docs/PROTOCOL.md section 1 "Hot-plug".
// Power: DETACHED = Molex off, probed by switching it on for 500 ms every 5 s (molexpwr.h); no switching during the key test.
// hp_poll() runs every loop() pass and never blocks, except for the attach procedure (up to ~3 s,
// never while the key test is active: it is deferred until KT STOP).
#pragma once
#include <stdint.h>
#include "bridge.h"

enum HpState { HP_DETACHED = 0, HP_ATTACHED };

void hp_begin(int devtype);            // devtype from the co-processor ATI (selects the pin-map order)
// Blocking attach: [boot: pin-map detect | runtime: PING], then GET, then SET or apply, as the spec says.
// boot = true keeps the boot diagnostics and does not queue a STATUS line. Returns true if a bridge answered.
bool hp_attach(bool boot, bool queue_status);
bool hp_rtc_resync(int64_t* diff_ms, bool* diff_ok);   // SET on the second edge + verify GET (blocking, ~2 s)
void hp_poll();                        // every loop() pass
void hp_ntp_synced();                  // call after a successful periodic NTP sync (not while the key test is active)
HpState hp_state();
void hp_queue_status(const char* fmt, ...) __attribute__((format(printf, 1, 2)));   // flushed when idle
