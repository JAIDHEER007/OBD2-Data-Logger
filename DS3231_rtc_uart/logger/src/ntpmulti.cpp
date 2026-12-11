#include "ntpmulti.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include "clock.h"
#include "console.h"

// ---- Configuration ----
#define NTPM_SPACING_MS   150      // between the start of two samples
#define NTPM_TIMEOUT_MS   600      // wait for one reply
#define NTPM_PORT         123

static const char* const kServers[NTPM_SERVERS_N] = {"time.google.com", "time.cloudflare.com", "pool.ntp.org", "time.nist.gov"};

const char* ntpm_server_name(int i) { return (i >= 0 && i < NTPM_SERVERS_N) ? kServers[i] : "?"; }

// ---- One sample ----
// T4 comes from polling parsePacket() in a tight loop (yield only): the receive time is then good to well under 1 ms.
static NtpReject one_sample(WiFiUDP& udp, IPAddress ip, int server, NtpSample* out) {
  while (udp.parsePacket() > 0) udp.clear();           // drop stale replies from earlier samples

  uint8_t req[NTP_PKT_LEN];
  int64_t t1 = clock_now_us();                         // as close to the send as the packet build allows
  ntpm_build_request(req, t1);
  if (!udp.beginPacket(ip, NTPM_PORT)) return NTPR_SHORT;
  udp.write(req, NTP_PKT_LEN);
  if (!udp.endPacket()) return NTPR_SHORT;

  uint32_t t0 = millis();
  while (millis() - t0 < NTPM_TIMEOUT_MS) {
    int n = udp.parsePacket();
    if (n > 0) {
      int64_t t4 = clock_now_us();
      uint8_t rep[NTP_PKT_LEN];
      int len = udp.read(rep, NTP_PKT_LEN);
      udp.clear();
      NtpReject r = ntpm_parse_reply(req, rep, len, t1, t4, out);
      if (r == NTPR_OK) { out->server = (uint8_t)server; return r; }
      // a bad packet (spoofed/stale): keep listening until the timeout
      continue;
    }
    yield();
  }
  return NTPR_SHORT;                                   // timeout
}

// ---- Sync ----
NtpResult ntpm_sync() {
  NtpSample samples[NTPM_SAMPLES];
  int n_ok = 0;

  IPAddress ips[NTPM_SERVERS_N];
  bool have[NTPM_SERVERS_N];
  int nsrv = 0;
  for (int i = 0; i < NTPM_SERVERS_N; i++) {           // resolve each name once per sync, skip failures
    have[i] = WiFi.hostByName(kServers[i], ips[i]) == 1;
    if (have[i]) nsrv++;
  }
  if (nsrv == 0) return ntpm_select(samples, 0, NTPM_SAMPLES);

  WiFiUDP udp;
  if (!udp.begin(0)) return ntpm_select(samples, 0, NTPM_SAMPLES);   // ephemeral local port

  int next = 0;
  for (int i = 0; i < NTPM_SAMPLES; i++) {
    while (!have[next % NTPM_SERVERS_N]) next++;       // round robin over the resolved servers
    int srv = next % NTPM_SERVERS_N; next++;
    uint32_t start = millis();
    NtpSample s;
    if (one_sample(udp, ips[srv], srv, &s) == NTPR_OK) samples[n_ok++] = s;
    while (millis() - start < NTPM_SPACING_MS) delay(1);   // pace the samples, 1 ms naps
  }
  udp.stop();
  return ntpm_select(samples, n_ok, NTPM_SAMPLES);
}
