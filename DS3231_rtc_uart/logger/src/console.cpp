#include "console.h"
#include <Arduino.h>
#include <atomic>
#include <stdarg.h>
#include <sys/time.h>

// ---- Configuration ----
#define CONSOLE_BAUD        115200
#define CONSOLE_RX_BUFFER   8192     // holds ~0.7 s of serial traffic if the loop stalls
#define CONSOLE_QUEUE_SLOTS 16       // non-K command lines waiting for loop()
#define CONSOLE_MAX_CMDS    16

// ---- State ----
struct LineSlot {
  uint16_t len;
  bool toolong;
  char data[CONSOLE_LINE_MAX + 2];
};

static LineSlot s_slots[CONSOLE_QUEUE_SLOTS];
static std::atomic<uint32_t> s_qhead{0};     // written by the reader
static std::atomic<uint32_t> s_qtail{0};     // written by console_poll
static volatile uint32_t s_drops = 0;
static volatile uint32_t s_rx_overflow = 0;

static char s_buf[CONSOLE_LINE_MAX + 2];     // +1 for a trailing '\r', +1 for NUL
static size_t s_n = 0;
static bool s_over = false;

static SemaphoreHandle_t s_mutex = nullptr;
static ConsoleLineHook s_hook = nullptr;
static bool (*s_busy_fn)() = nullptr;
static volatile bool s_quiet = false;
static ConsoleCmd s_cmds[CONSOLE_MAX_CMDS];
static size_t s_ncmds = 0;

// ---- Reader ----
static void finish_line(int64_t ts_us) {
  size_t len = s_n;
  if (len > 0 && s_buf[len - 1] == '\r') len--;            // tolerate CRLF
  bool toolong = s_over || len > CONSOLE_LINE_MAX;
  if (len > CONSOLE_LINE_MAX) len = CONSOLE_LINE_MAX;
  s_buf[len] = '\0';
  s_n = 0; s_over = false;
  if (len == 0 && !toolong) return;

  if (s_hook && s_hook(s_buf, len, ts_us, toolong)) return;

  uint32_t h = s_qhead.load(std::memory_order_relaxed);
  uint32_t t = s_qtail.load(std::memory_order_acquire);
  if (h - t >= CONSOLE_QUEUE_SLOTS) { s_drops = s_drops + 1; return; }
  LineSlot& s = s_slots[h % CONSOLE_QUEUE_SLOTS];
  s.len = (uint16_t)len; s.toolong = toolong;
  memcpy(s.data, s_buf, len + 1);
  s_qhead.store(h + 1, std::memory_order_release);
}

// Drain everything the UART has. The timestamp is taken at the byte that completes a line.
static void drain() {
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  int c;
  while ((c = Serial.read()) >= 0) {
    if (c == '\n') {
      struct timeval tv; gettimeofday(&tv, nullptr);
      finish_line((int64_t)tv.tv_sec * 1000000LL + tv.tv_usec);
    } else if (s_n < sizeof(s_buf) - 1) {
      s_buf[s_n++] = (char)c;
    } else {
      s_over = true;                                        // keep the start of the line, discard the rest
    }
  }
  xSemaphoreGive(s_mutex);
}

void console_lock() { xSemaphoreTake(s_mutex, portMAX_DELAY); }
void console_unlock() { xSemaphoreGive(s_mutex); }

// ---- Public setup ----
void console_begin() {
  s_mutex = xSemaphoreCreateMutex();
  Serial.setRxBufferSize(CONSOLE_RX_BUFFER);               // must come before begin()
  Serial.onReceiveError([](hardwareSerial_error_t err) {
    if (err == UART_FIFO_OVF_ERROR || err == UART_BUFFER_FULL_ERROR) s_rx_overflow = s_rx_overflow + 1;
  });
  Serial.onReceive([]() { drain(); }, false);              // timestamp lines even if loop() is busy on the SD
  Serial.begin(CONSOLE_BAUD);
}

void console_add(const ConsoleCmd* cmds, size_t n) {
  for (size_t i = 0; i < n && s_ncmds < CONSOLE_MAX_CMDS; i++) s_cmds[s_ncmds++] = cmds[i];
}
void console_set_line_hook(ConsoleLineHook hook) { s_hook = hook; }
void console_set_busy_fn(bool (*fn)()) { s_busy_fn = fn; }
void console_set_quiet(bool quiet) { s_quiet = quiet; }
uint32_t console_rx_overflow() { return s_rx_overflow; }
uint32_t console_queue_drops() { return s_drops; }

// ---- Dispatch ----
static void dispatch(LineSlot& s) {
  char* line = s.data;
  char* sp = strchr(line, ' ');
  char* args = (char*)"";
  if (sp) { *sp = '\0'; args = sp + 1; while (*args == ' ') args++; }

  if (s.toolong) { Serial.printf("ERR %s toolong\n", line); return; }

  for (size_t i = 0; i < s_ncmds; i++) {
    if (strcmp(line, s_cmds[i].name) != 0) continue;
    if (s_busy_fn && s_busy_fn() && !s_cmds[i].allowWhenBusy) { Serial.printf("ERR %s busy\n", line); return; }
    s_cmds[i].fn(line, args);
    return;
  }
  Serial.printf("ERR %s unknown\n", line);
}

void console_poll() {
  drain();                                                 // safety net for the event callback
  static uint32_t reported_drops = 0;
  if (s_drops != reported_drops) { reported_drops = s_drops; console_errorf("console queue full, line dropped"); }

  while (true) {
    uint32_t t = s_qtail.load(std::memory_order_relaxed);
    uint32_t h = s_qhead.load(std::memory_order_acquire);
    if (t == h) break;
    dispatch(s_slots[t % CONSOLE_QUEUE_SLOTS]);
    s_qtail.store(t + 1, std::memory_order_release);       // free the slot only after use
  }
}

// ---- Debug output ----
static void vprint(const char* fmt, va_list ap) {
  char b[160];
  vsnprintf(b, sizeof(b), fmt, ap);
  Serial.print("# "); Serial.println(b);
}
void console_debugf(const char* fmt, ...) {
  if (s_quiet) return;
  va_list ap; va_start(ap, fmt); vprint(fmt, ap); va_end(ap);
}
void console_errorf(const char* fmt, ...) {
  va_list ap; va_start(ap, fmt); vprint(fmt, ap); va_end(ap);
}
