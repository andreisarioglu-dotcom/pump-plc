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
