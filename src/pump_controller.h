#pragma once

// =============================================================================
// PUMP CONTROLLER
//
// Il relè CH1 (GP1) è cablato sul contatto NO (Normally Open).
//
// setPumpAllowed(false) → relè NON eccitato → GPIO LOW  → pompa SPENTA
//                         (default fail-safe a ogni boot e in ogni condizione di errore)
// setPumpAllowed(true)  → relè eccitato     → GPIO HIGH → pompa ACCESA
//                         (solo su comando attivo e valido da AUTO o MANUAL)
//
// Lo stato iniziale a ogni boot è SEMPRE false: la pompa non può accendersi
// "per caso" durante o dopo un riavvio/crash.
// =============================================================================

void pumpControllerInit();
void setPumpAllowed(bool allowed);
bool isPumpAllowed();

// Callback invocata SOLO quando lo stato pompa CAMBIA davvero (ON<->OFF),
// qualunque sia la causa (web, email, AgBot, watchdog, timer, OTA, Serial).
// Registrata in setup() DOPO pumpControllerInit: l'init non la fa mai scattare.
// Viene chiamata in modo sincrono dal task main (mai da ISR).
typedef void (*PumpChangeCallback)(bool pumpOn);
void pumpSetChangeCallback(PumpChangeCallback cb);
