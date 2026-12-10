// console.h: PC <-> logger console on USB serial (reusable, permanent across firmwares).
// - A reader assembles lines and timestamps each '\n' immediately (it runs from the UART
//   event callback, and again from console_poll() as a safety net, never losing bytes).
// - A line hook can claim lines in the reader context (the key test uses it for 'K <key>').
// - Other lines are queued and dispatched from console_poll() to registered handlers.
// - Debug lines are prefixed "# " and suppressed while the quiet flag is set (key test).
#pragma once
#include <stdint.h>
#include <stddef.h>

#define CONSOLE_LINE_MAX 200

typedef void (*ConsoleHandler)(const char* cmd, char* args);   // args: text after the command word ("" if none)

struct ConsoleCmd {
  const char* name;
  ConsoleHandler fn;
  bool allowWhenBusy;      // runs even while the busy function returns true
};

// Called in the reader context for every complete line, with the arrival time. Return true to claim it.
// Must be fast and must not print. `toolong` means the line exceeded CONSOLE_LINE_MAX (buf holds its start).
typedef bool (*ConsoleLineHook)(const char* line, size_t len, int64_t ts_us, bool toolong);

void console_begin();                          // Serial.begin(115200) with an 8 KB RX buffer, error counting
void console_add(const ConsoleCmd* cmds, size_t n);
void console_set_line_hook(ConsoleLineHook hook);
void console_set_busy_fn(bool (*fn)());        // true -> commands without allowWhenBusy get "ERR <cmd> busy"
void console_set_quiet(bool quiet);            // true -> console_debugf prints nothing
void console_poll();                           // call every loop(): drain + dispatch, never blocks

// Reader lock: taken around anything that must not interleave with the reader.
void console_lock();
void console_unlock();

uint32_t console_rx_overflow();                // UART FIFO overflow + RX buffer full events since boot
uint32_t console_queue_drops();                // complete lines dropped because the command queue was full

void console_debugf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));   // "# ..." unless quiet
void console_errorf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));   // "# ..." always
