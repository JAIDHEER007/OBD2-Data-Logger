#include "hotplug.h"
#include <Arduino.h>
#include <stdarg.h>
#include "clock.h"
#include "console.h"
#include "keytest.h"
#include "molexpwr.h"
#include "timesync.h"

// ---- Configuration ----
#define HP_PROBE_PERIOD_MS    5000     // DETACHED: power-gated probe cycle this often
#define HP_PROBE_LISTEN_MS    500      // probe: listen this long for a $HB or PONG after power-on
#define HP_PROBE_PING_AT_MS   250      // probe: one background PING at this offset (bridge on old firmware has no HB)
#define HP_HEALTH_PING_MS     2000     // ATTACHED: health PING period
#define HP_MAX_MISSES         3        // consecutive health PING misses before DETACHED
#define HP_HB_QUIET_MS        500      // after an attach, ignore HBs already in flight
#define HP_ATTACH_RETRY_MS    5000     // after a failed attach, don't start another one for this long
#define HP_RESET_MIN_MS       (30UL * 60UL * 1000UL)   // at most one NTP-driven DS3231 SET per 30 min
#define HP_STATUS_SLOTS       8
#define HP_STATUS_LEN         160

// ---- State ----
static HpState s_hp = HP_DETACHED;
static int s_devtype = 0;
static bool s_attach_pending = false;
static uint32_t s_last_ping_ms = 0;
static int s_misses = 0;
static bool s_probing = false;          // a probe cycle is listening (power is on)
static bool s_probe_pinged = false;
static uint32_t s_probe_t0 = 0;
static uint32_t s_next_probe = 0;
static bool s_off_pending = false;      // detached during the key test: power off after KT STOP
static uint32_t s_attach_block_until = 0;
static bool s_have_set = false;
static uint32_t s_last_set_ms = 0;
static char s_q[HP_STATUS_SLOTS][HP_STATUS_LEN];
static int s_qn = 0;

static bool due(uint32_t t) { return (int32_t)(millis() - t) >= 0; }

void hp_begin(int devtype) { s_devtype = devtype; s_last_ping_ms = millis(); s_next_probe = millis() + HP_PROBE_PERIOD_MS; }
HpState hp_state() { return s_hp; }

// ---- STATUS queue ----
void hp_queue_status(const char* fmt, ...) {
  if (s_qn >= HP_STATUS_SLOTS) return;               // full: drop the newest, the state itself is still live
  va_list ap; va_start(ap, fmt);
  vsnprintf(s_q[s_qn++], HP_STATUS_LEN, fmt, ap);
  va_end(ap);
}

static void flush_status() {
  if (keytest_active()) return;                      // never print during the key test
  for (int i = 0; i < s_qn; i++) Serial.println(s_q[i]);
  s_qn = 0;
}

// ---- DS3231 re-set ----
bool hp_rtc_resync(int64_t* diff_ms, bool* diff_ok) {
  *diff_ok = false;
  if (!bridge_set_next_second()) return false;
  s_have_set = true; s_last_set_ms = millis();
  RtcReading v;
  if (ts_read_rtc(&v)) { *diff_ms = v.sys_minus_rtc_ms; *diff_ok = true; }
  return true;
}

// ---- Attach ----
// DETACHED means the Molex is unpowered, except while the key test runs (a power dip must never hit a test).
static void power_down() {
  if (keytest_active()) s_off_pending = true;
  else { s_off_pending = false; molex_power_off(); }
  s_next_probe = millis() + HP_PROBE_PERIOD_MS;
}

static void set_detached(bool from_attached, bool queue_status) {
  s_hp = HP_DETACHED;
  bridge_mark_detached();
  power_down();
  if (from_attached) {
    console_debugf("bridge detached");
    if (queue_status) hp_queue_status("STATUS bridge state=NO_BRIDGE power=off");
  }
}

bool hp_attach(bool boot, bool queue_status) {
  bool was_attached = (s_hp == HP_ATTACHED);
  s_probing = false; s_attach_pending = false;
  BridgeState b = boot ? bridge_detect(s_devtype) : bridge_ping();
  s_misses = 0;
  s_last_ping_ms = millis();
  if (b == BRIDGE_NO_BRIDGE) {
    s_attach_block_until = millis() + HP_ATTACH_RETRY_MS;
    bridge_bg_quiet_hb(HP_HB_QUIET_MS);
    if (!boot) console_debugf("bridge attach failed: %s", bridge_last_error());
    set_detached(was_attached, queue_status);
    return false;
  }
  s_hp = HP_ATTACHED;
  s_off_pending = false;
  console_debugf("bridge %s fw=%s", bridge_state_name(b), bridge_fw());

  const char* rtc_set = "SKIP";
  char diff[16] = "NA";
  if (b == BRIDGE_RTC_OK) {
    RtcReading r;
    if (!ts_read_rtc(&r)) {
      console_debugf("rtc read failed: %s", bridge_last_error());
    } else if (clock_source() == SRC_NTP) {
      // NTP is the master: rewrite the DS3231 (even if OSF: the SET clears it), then verify.
      int64_t d; bool dok;
      bool ok = hp_rtc_resync(&d, &dok);
      rtc_set = ok ? "OK" : "FAIL";
      if (ok && dok) snprintf(diff, sizeof(diff), "%d", (int)d);
      if (!ok) console_debugf("rtc set FAIL: %s", bridge_last_error());
    } else if (r.t.osf) {
      console_debugf("rtc OSF (not trusted)");
    } else {
      ts_apply_rtc(r);                                // source = RTC
      if (boot) ts_mark_rtc_offset();                 // lets the first NTP sync report the DS3231 drift
      console_debugf("rtc time=%s applied", r.t.iso);
    }
  }
  bridge_bg_quiet_hb(HP_HB_QUIET_MS);                 // the bridge is claimed now: drop HBs still in flight
  if (queue_status)
    hp_queue_status("STATUS bridge state=%s fw=%s rtc_set=%s sys_minus_rtc_ms=%s source=%s power=on",
                    bridge_state_name(b), bridge_fw(), rtc_set, diff, clock_source_name());
  return true;
}

// ---- Probe cycle (DETACHED, power gated) ----
static void probe_step(uint32_t now, bool kt) {
  if (s_probing) {
    uint32_t el = now - s_probe_t0;
    if (!s_probe_pinged && el >= HP_PROBE_PING_AT_MS) {
      s_probe_pinged = true;
      if (!bridge_bg_ping_pending()) bridge_bg_ping_send();
    }
    if (el >= HP_PROBE_LISTEN_MS) { s_probing = false; power_down(); }   // nothing there: unpower (deferred if a key test started meanwhile)
    return;
  }
  if (s_attach_pending) return;
  if (s_off_pending) { if (!kt) power_down(); return; }
  if (kt || !due(s_next_probe)) return;                // never switch power during the key test
  molex_power_on();                                    // soft start, blocks ~20 ms
  bridge_bg_take_hb(); bridge_bg_ping_result();        // forget anything stale
  s_probing = true; s_probe_pinged = false; s_probe_t0 = millis();
}

// ---- Poll ----
void hp_poll() {
  bridge_bg_poll();
  bool kt = keytest_active();
  uint32_t now = millis();

  bool hb = bridge_bg_take_hb();
  int r = bridge_bg_ping_result();

  if (s_hp == HP_ATTACHED) {
    if (hb && due(s_attach_block_until)) s_attach_pending = true;       // bridge rebooted
    if (r == 1) s_misses = 0;
    else if (r == 2 && ++s_misses >= HP_MAX_MISSES) { s_misses = 0; set_detached(true, true); }   // STATUS waits for KT STOP
    if (s_hp == HP_ATTACHED && !bridge_bg_ping_pending() && !s_attach_pending && now - s_last_ping_ms >= HP_HEALTH_PING_MS) {
      s_last_ping_ms = now; bridge_bg_ping_send();
    }
  } else {
    if (hb || r == 1) { s_attach_pending = true; s_probing = false; }   // found a live bridge (power is on)
    probe_step(now, kt);
  }

  if (s_attach_pending && !kt) {                      // deferred while the key test runs
    s_attach_pending = false;
    hp_attach(false, true);
  }
  flush_status();
}

// ---- NTP re-sync ----
void hp_ntp_synced() {
  if (s_hp != HP_ATTACHED || bridge_state() != BRIDGE_RTC_OK) return;
  if (s_have_set && millis() - s_last_set_ms < HP_RESET_MIN_MS) return;
  int64_t d; bool dok;
  if (!hp_rtc_resync(&d, &dok)) { hp_queue_status("STATUS rtc_set fail"); return; }
  if (dok) hp_queue_status("STATUS rtc_set ok sys_minus_rtc_ms=%d", (int)d);
  else hp_queue_status("STATUS rtc_set ok sys_minus_rtc_ms=NA");
}
