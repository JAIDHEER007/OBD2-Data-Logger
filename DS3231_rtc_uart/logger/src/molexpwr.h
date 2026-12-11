// molexpwr.h: owner of the Molex 5 V switch (GPIO12, P-MOSFET high side, HIGH = on).
// The switch has no current limit, so power-on is a 20 ms PWM soft start and the connector is never left
// live without a bridge (see hotplug.cpp).
#pragma once
void molex_power_on();        // soft start (blocks ~20 ms), then plain HIGH. No-op if already on.
void molex_power_off();       // plain LOW
bool molex_power_is_on();
