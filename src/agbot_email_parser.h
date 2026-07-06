#pragma once
#include <Arduino.h>

// =============================================================================
// AgBot Email Parser — Task 7
//
// Legge email AgBot via IMAP (BODY.PEEK[]), estrae il livello percentuale
// della cisterna, controlla la pompa in base a soglie configurabili da NVS/web.
//
// Logica di controllo:
//   pct <= LOW_PCT  → setPumpAllowed(true)  — pompa ON (se non già ON)
//   pct >= HIGH_PCT → setPumpAllowed(false) — pompa OFF (se non già OFF)
//   LOW < pct < HIGH → nessuna azione, mantieni stato corrente, logga valore
//   Nessuna percentuale trovata → parse error: flag, LED giallo, notifica email
//
// Sicurezza PUMP_ON_MAX: dopo PUMP_MAX_H ore dalla accensione AgBot, pompa OFF
// automatica + notifica email (protezione contro cisterna che straripa).
//
// Soglie salvate in NVS (Preferences), configurabili a runtime via dashboard web.
// =============================================================================

// Init: carica soglie da NVS (usa default 60/71/4 se primo boot o NVS corrotto)
void agbotParserInit();

// Chiamata dal loop() ogni EMAIL_POLL_INTERVAL_MS quando WiFi è connesso.
// 1. Controlla PUMP_ON_MAX timeout (sicurezza)
// 2. Fetcha email AgBot via IMAP (BODY.PEEK[], filtrando per AGBOT_SENDER_DOMAIN)
// 3. Per ogni email: estrae %, applica logica controllo pompa, resetta watchdog
void agbotEmailCheck();

// Estrae percentuale da subject e/o body.
// Strategia: ULTIMA occorrenza di \d+(\.\d+)?\s*% — in testi come "era 71%, ora 60%"
// il valore più a destra è il più recente.
// Controlla prima il subject, poi il body come fallback.
// Ritorna valore intero arrotondato, -1 se non trovato.
int extractPercentage(const char* subject, const char* body);

// Ultimo valore % AgBot ricevuto (-1 se mai ricevuto)
int agbotGetLastValue();

// millis() dell'ultimo evento AgBot valido (0 se mai ricevuto)
unsigned long agbotGetLastEventMs();

// true se l'ultimo evento AgBot è arrivato entro STALE_DATA_TIMEOUT_MS.
// Delega a getSecondsSinceAgbot() di system_health per evitare duplicazione.
bool agbotIsDataFresh();

// Getter soglie correnti (usati da web_server.cpp per dashboard e API)
int agbotGetLowPct();
int agbotGetHighPct();
int agbotGetMaxHours();

// Aggiorna soglie e le persiste in NVS.
// Validazione server-side:
//   - lowPct e highPct devono essere in [1, 99]
//   - lowPct DEVE essere < highPct
//   - maxHours deve essere in [1, 72]
// Ritorna false e non modifica lo stato se la validazione fallisce.
bool agbotSetThresholds(int lowPct, int highPct, int maxHours);

// Mittente AgBot (match substring sul From IMAP) — NVS "email"/"agbot_from",
// default AGBOT_SENDER_DOMAIN di config.h. Configurabile via dashboard web.
String agbotGetSenderDomain();
bool   agbotSetSenderDomain(const String& sender);

// ---------------------------------------------------------------------------
// Test senza email reale (solo in build DEBUG_AGBOT — definito in config.h)
// ---------------------------------------------------------------------------
#ifdef DEBUG_AGBOT
// Simula ricezione email AgBot via Serial senza aprire una sessione IMAP.
// Uso (da Serial Monitor):
//   agbot_test 65   → simula email con livello 65%
//   agbot_test 71   → simula email con livello 71%
//   agbot_test bad  → simula email AgBot con testo non riconoscibile (no %)
void agbotTestInject(const String& arg);
#endif
