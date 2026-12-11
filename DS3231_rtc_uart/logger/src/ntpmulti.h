// ntpmulti.h: multi-sample NTP client over WiFiUDP. Several samples round-robin over a few servers,
// the sample with the minimum round-trip delay wins (its offset error is at most delay/2).
// ntpm_sync() blocks for about 1.5 s (worst case ~5 s plus DNS): never call it during the key test.
#pragma once
#include <stdint.h>
#include "ntpmulti_math.h"

#define NTPM_SERVERS_N 4
#define NTPM_SAMPLES   8      // samples per sync
const char* ntpm_server_name(int i);

NtpResult ntpm_sync();     // result.ok false -> no usable sample (check n_ok, n_total)
