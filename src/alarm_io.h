#pragma once

void alarmIoInit();

// Chiama ogni loop() — aggiorna LED e buzzer in base allo stato di sistema.
// Non blocca: il blinking e i beep periodici sono gestiti internamente con millis().
void alarmIoUpdate();

// Beep di boot (doppio tono ascendente — conferma avvio)
void beepBoot();

// Beep singolo di notifica (evento AgBot non interpretato, ecc.)
void beepSingle();

// Flash LED non bloccanti (overlay temporaneo sullo stato corrente):
// - ledFlashEmail():   ciano lampeggiante ~1.5s — email ricevuta (AgBot o comando)
// - ledFlashWifiOk():  ciano fisso ~2s — WiFi appena connesso con successo
void ledFlashEmail();
void ledFlashWifiOk();
