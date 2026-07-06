#include "pump_controller.h"
#include "pins.h"
#include <Arduino.h>

static bool _pumpAllowed = false;  // default fail-safe

// CH2 è la RIDONDANZA di CH1: si eccita/de-eccita sempre insieme.
// Se il relè CH1 si guasta, la pompa resta comandata da CH2.
// Cablaggio consigliato: contatti NO di CH1 e CH2 in SERIE — la pompa gira
// solo se ENTRAMBI i relè sono eccitati; qualunque guasto (bobina bruciata,
// contatto che non chiude) porta la pompa in OFF (fail-safe).
// In parallelo invece si copre il guasto "contatto che non chiude" ma un
// contatto incollato terrebbe la pompa accesa — scegliere con l'elettricista.

void pumpControllerInit() {
    pinMode(PIN_RELAY_CH1, OUTPUT);
    pinMode(PIN_RELAY_CH2, OUTPUT);
    digitalWrite(PIN_RELAY_CH1, LOW);  // relè a riposo = pompa spenta
    digitalWrite(PIN_RELAY_CH2, LOW);
    _pumpAllowed = false;
}

void setPumpAllowed(bool allowed) {
    _pumpAllowed = allowed;
    digitalWrite(PIN_RELAY_CH1, allowed ? HIGH : LOW);
    digitalWrite(PIN_RELAY_CH2, allowed ? HIGH : LOW);   // ridondanza
}

bool isPumpAllowed() {
    return _pumpAllowed;
}
