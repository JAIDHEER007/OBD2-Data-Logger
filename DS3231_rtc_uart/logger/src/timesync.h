// timesync.h: time-source logic. DS3231 (via the bridge) -> system clock, WiFi + NTP -> system clock,
// system clock -> DS3231. Priority is NTP, then DS3231, then unsynced (flagged, never hidden).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "ntpmulti.h"
#include "bridge.h"

struct RtcReading {
  BridgeTime t;
  int64_t sys_minus_rtc_ms;     // system clock minus the DS3231 at the same instant (2 ms-ish resolution)
};

bool ts_read_rtc(RtcReading* r);                 // fresh GET on the seconds edge; false -> bridge_last_error()
void ts_apply_rtc(const RtcReading& r);          // set the system clock from it; source = RTC
void ts_mark_rtc_offset();                       // remember "RTC-derived time minus esp_timer" for the NTP drift report

bool ts_wifi_connect(uint32_t timeout_ms);       // STA connect; false on timeout. Never prints the password.
bool ts_wifi_connected();
void ts_ntp_init();                              // UTC timezone

struct TsNtpInfo {
  NtpResult res;
  const char* server;                            // "none" on failure
  const char* applied;                           // "step" | "slew" | "none"
};
bool ts_ntp_sync(TsNtpInfo* info);               // blocking (~1.5 s, worst ~5 s): multi-sample NTP, apply, source = NTP. Updates the schedule.
void ts_ntp_fmt(const TsNtpInfo* i, char* out, size_t n);   // "offset_ms=.. delay_ms=.. server=.. stratum=.. samples=../.. spread_ms=.."
bool ts_ntp_due(bool allowed);                   // scheduler: hourly, retry, WiFi reconnect. allowed=false defers (key test)
bool ts_ntp_have_drift(int64_t* rtc_minus_ntp_ms);   // drift measured at the first NTP sync after ts_mark_rtc_offset()
