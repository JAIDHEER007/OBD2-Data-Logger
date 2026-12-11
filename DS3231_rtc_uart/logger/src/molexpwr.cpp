#include "molexpwr.h"
#include <Arduino.h>
#include "timelink_protocol.h"

// ---- Configuration ----
#define MP_PWM_HZ        20000    // above audible, well below what the gate driver can follow
#define MP_PWM_BITS      8
#define MP_RAMP_STEPS    20       // 1 ms per step -> 20 ms ramp 0..100 %

static bool s_on = false;

void molex_power_on() {
  if (s_on) return;
  // Ramp the duty so the bridge's input capacitor charges gradually (a hard switch-on dips the ONE+ supply).
  if (ledcAttach(TL_LOGGER_PWR_PIN, MP_PWM_HZ, MP_PWM_BITS)) {
    const uint32_t maxduty = (1u << MP_PWM_BITS) - 1;
    for (int i = 1; i <= MP_RAMP_STEPS; i++) {
      ledcWrite(TL_LOGGER_PWR_PIN, maxduty * i / MP_RAMP_STEPS);
      delay(1);
    }
    ledcDetach(TL_LOGGER_PWR_PIN);
  }
  pinMode(TL_LOGGER_PWR_PIN, OUTPUT);       // also the fallback if LEDC could not attach
  digitalWrite(TL_LOGGER_PWR_PIN, HIGH);
  s_on = true;
}

void molex_power_off() {
  pinMode(TL_LOGGER_PWR_PIN, OUTPUT);
  digitalWrite(TL_LOGGER_PWR_PIN, LOW);
  s_on = false;
}

bool molex_power_is_on() { return s_on; }
