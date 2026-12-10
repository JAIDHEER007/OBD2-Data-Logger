// keytest.h: key-test mode. 'K <key>' lines are timestamped by the console reader, queued in a
// RAM ring, and appended to /keytest/<run_id>.csv by keytest_poll(). Spec: docs/PROTOCOL.md section 2.
#pragma once
#include <stdbool.h>

void keytest_register();      // registers the KT command and the line hook, sets the busy function
void keytest_poll();          // call every loop(): SD writer, never blocks long
bool keytest_active();
