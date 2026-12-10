// clock.h: system clock helpers and the "where did this time come from" flag.
#pragma once
#include <stdint.h>

enum ClockSource { SRC_NONE = 0, SRC_RTC = 1, SRC_NTP = 2 };

ClockSource clock_source();
void clock_set_source(ClockSource s);
const char* clock_source_name();           // "NONE" / "RTC" / "NTP"

int64_t clock_now_us();                    // UTC microseconds since 1970 (gettimeofday)
void clock_set_us(int64_t us);             // settimeofday
void clock_now_iso_ms(char* out);          // out >= 25 bytes, "YYYY-MM-DDTHH:MM:SS.mmmZ"
