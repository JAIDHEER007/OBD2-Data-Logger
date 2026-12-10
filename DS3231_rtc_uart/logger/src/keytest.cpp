#include "keytest.h"
#include <Arduino.h>
#include <SD.h>
#include <atomic>
#include "clock.h"
#include "console.h"
#include "sdfs.h"
#include "timeutil.h"

// ---- Configuration ----
#define KT_DIR            "/keytest"
#define KT_RING_BYTES     32768      // power of two; 2 s of 100 keys/s at the 108 B worst-case record is 21.6 KB
#define KT_FLUSH_MS       50         // flush at most this often (a flush per record would stall the reader)
#define KT_WRITE_CHUNK    2048
#define KT_RETRY_MS       500        // after an SD write error
#define KT_KEY_MAX        64
#define KT_RECORD_MAX     (10 + 1 + KT_KEY_MAX + 1 + 24 + 1 + 4 + 1)

// ---- State ----
static volatile bool s_active = false;
static File s_file;
static char s_path[96];

static uint8_t s_ring[KT_RING_BYTES];
static std::atomic<uint32_t> s_head{0};        // producer: console reader
static std::atomic<uint32_t> s_tail{0};        // consumer: keytest_poll

static volatile uint32_t s_seq = 0;            // valid keys queued
static volatile uint32_t s_bad = 0;
static volatile uint32_t s_ring_ovf = 0;
static uint32_t s_rx_overflow_base = 0;
static uint32_t s_reported_ovf = 0;

static uint32_t s_last_flush_ms = 0;
static uint32_t s_retry_at_ms = 0;
static bool s_dirty = false;
static bool s_sd_error = false;

bool keytest_active() { return s_active; }
static bool busy() { return s_active; }

// ---- Producer (runs in the console reader context: fast, no printing, no SD) ----
static bool valid_key(const char* k, size_t n) {
  if (n < 1 || n > KT_KEY_MAX) return false;
  for (size_t i = 0; i < n; i++) {
    char c = k[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

static bool on_line(const char* line, size_t len, int64_t ts_us, bool toolong) {
  if (!s_active) return false;
  if (line[0] != 'K' || !(len == 1 || line[1] == ' ' || toolong)) return false;   // not a K line: normal dispatch
  if (toolong || !valid_key(line + 2, len >= 2 ? len - 2 : 0)) { s_bad = s_bad + 1; return true; }

  char rec[KT_RECORD_MAX];
  size_t o = tu_utoa(rec, s_seq + 1);
  rec[o++] = ',';
  memcpy(rec + o, line + 2, len - 2); o += len - 2;
  rec[o++] = ',';
  tu_format_iso_ms(ts_us, rec + o); o += 24;
  rec[o++] = ',';
  const char* src = clock_source_name();
  size_t sl = strlen(src); memcpy(rec + o, src, sl); o += sl;
  rec[o++] = '\n';

  uint32_t h = s_head.load(std::memory_order_relaxed);
  uint32_t t = s_tail.load(std::memory_order_acquire);
  if (KT_RING_BYTES - (h - t) < o) { s_bad = s_bad + 1; s_ring_ovf = s_ring_ovf + 1; return true; }   // never silent: counted + reported
  for (size_t i = 0; i < o; i++) s_ring[(h + i) & (KT_RING_BYTES - 1)] = (uint8_t)rec[i];
  s_head.store(h + (uint32_t)o, std::memory_order_release);
  s_seq = s_seq + 1;                                    // seq counts valid keys that were queued
  return true;
}

// ---- Consumer (loop context) ----
// Writes everything queued. Returns false if the SD write failed (data stays queued).
static bool write_queued() {
  while (true) {
    uint32_t t = s_tail.load(std::memory_order_relaxed);
    uint32_t h = s_head.load(std::memory_order_acquire);
    uint32_t avail = h - t;
    if (avail == 0) return true;
    uint32_t idx = t & (KT_RING_BYTES - 1);
    uint32_t n = KT_RING_BYTES - idx;                  // contiguous run up to the wrap point
    if (n > avail) n = avail;
    if (n > KT_WRITE_CHUNK) n = KT_WRITE_CHUNK;
    size_t w = s_file.write(s_ring + idx, n);
    if (w > 0) { s_dirty = true; s_tail.store(t + (uint32_t)w, std::memory_order_release); }
    if (w != n) return false;
  }
}

static void do_flush() {
  s_file.flush();
  s_last_flush_ms = millis();
  s_dirty = false;
}

void keytest_poll() {
  if (s_ring_ovf != s_reported_ovf) { s_reported_ovf = s_ring_ovf; console_errorf("kt ring overflow"); }
  if (!s_active) return;
  uint32_t now = millis();
  if (s_sd_error && (int32_t)(now - s_retry_at_ms) < 0) return;
  if (!write_queued()) {
    if (!s_sd_error) console_errorf("kt sd write failed");
    s_sd_error = true; s_retry_at_ms = now + KT_RETRY_MS;
    return;
  }
  s_sd_error = false;
  if (s_dirty && now - s_last_flush_ms >= KT_FLUSH_MS) do_flush();
}

// ---- Commands ----
static bool run_id_valid(const char* id) {
  size_t n = strlen(id);
  if (n < 1 || n > 32) return false;
  for (size_t i = 0; i < n; i++) {
    char c = id[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-')) return false;
  }
  return true;
}

static void kt_start(char* id) {
  if (s_active) { Serial.println("ERR KT active"); return; }
  if (!run_id_valid(id)) { Serial.println("ERR KT badarg"); return; }
  if (!sdfs_ok() || !sdfs_ensure_dir(KT_DIR)) { Serial.println("ERR KT sd"); return; }
  snprintf(s_path, sizeof(s_path), KT_DIR "/%s.csv", id);
  if (SD.exists(s_path)) { Serial.println("ERR KT exists"); return; }
  s_file = SD.open(s_path, FILE_APPEND);               // append mode: never truncates
  static const char header[] = "seq,key,logger_utc,source\n";
  if (!s_file || s_file.write((const uint8_t*)header, sizeof(header) - 1) != sizeof(header) - 1) {
    if (s_file) s_file.close();
    SD.remove(s_path);
    Serial.println("ERR KT sd");
    return;
  }
  s_file.flush();

  s_head.store(0); s_tail.store(0);
  s_seq = 0; s_bad = 0; s_ring_ovf = 0; s_reported_ovf = 0;
  s_rx_overflow_base = console_rx_overflow();
  s_dirty = false; s_sd_error = false; s_last_flush_ms = millis();
  sdfs_set_locked_path(s_path);
  console_set_quiet(true);
  s_active = true;                                     // from here the reader queues K lines
  Serial.printf("OK KT START path=%s source=%s\n", s_path, clock_source_name());
}

static void kt_stop() {
  if (!s_active) { Serial.println("ERR KT inactive"); return; }
  s_active = false;
  console_lock(); console_unlock();                    // let a reader pass that is mid-line finish
  bool ok = write_queued();
  if (ok) { s_file.flush(); }
  s_file.close();
  sdfs_set_locked_path(nullptr);
  console_set_quiet(false);
  uint32_t ovf = console_rx_overflow() - s_rx_overflow_base;
  if (!ok || s_sd_error) {
    Serial.printf("ERR KT sd count=%u bad=%u rx_overflow=%u path=%s\n", (unsigned)s_seq, (unsigned)s_bad, (unsigned)ovf, s_path);
  } else {
    Serial.printf("OK KT STOP count=%u bad=%u rx_overflow=%u path=%s\n", (unsigned)s_seq, (unsigned)s_bad, (unsigned)ovf, s_path);
  }
}

static void cmd_kt(const char*, char* args) {
  char* sp = strchr(args, ' ');
  char* rest = (char*)"";
  if (sp) { *sp = '\0'; rest = sp + 1; while (*rest == ' ') rest++; }
  if (strcmp(args, "START") == 0) {
    if (strchr(rest, ' ')) { Serial.println("ERR KT badarg"); return; }
    kt_start(rest);
  } else if (strcmp(args, "STOP") == 0 && *rest == '\0') {
    kt_stop();
  } else {
    Serial.println("ERR KT badarg");
  }
}

static void cmd_k(const char*, char*) {
  // Only reached when the key test is NOT active (active K lines are claimed by the reader hook).
  Serial.println("ERR K inactive");
}

void keytest_register() {
  static const ConsoleCmd cmds[] = { {"KT", cmd_kt, true}, {"K", cmd_k, true} };
  console_add(cmds, 2);
  console_set_line_hook(on_line);
  console_set_busy_fn(busy);
}
