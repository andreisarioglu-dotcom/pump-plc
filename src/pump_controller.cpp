#include "pump_controller.h"
#include "pins.h"
#include <Arduino.h>

static bool _pumpAllowed = false;  // default fail-safe

void pumpControllerInit() {
    pinMode(PIN_RELAY_CH1, OUTPUT);
    digitalWrite(PIN_RELAY_CH1, LOW);  // relè a riposo = pompa spenta
    _pumpAllowed = false;
}

void setPumpAllowed(bool allowed) {
    _pumpAllowed = allowed;
    digitalWrite(PIN_RELAY_CH1, allowed ? HIGH : LOW);
}

bool isPumpAllowed() {
    return _pumpAllowed;
}
