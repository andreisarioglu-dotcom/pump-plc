#pragma once

// =============================================================================
// STUB — Task 7 (in attesa del sample email AgBot reale)
//
// Questo modulo gestirà:
//  1. Connessione IMAP read-only alla casella email
//  2. Ricerca email non lette da AGBOT_SENDER_DOMAIN
//  3. Parsing soggetto/corpo per estrarre: ID cisterna, soglia (alta/bassa),
//     percentuale livello se presente
//  4. Azione sulla pompa in base a PUMP_MODE (FILL o DRAIN)
//  5. Se il parsing fallisce: NON eseguire azioni sulla pompa, segnalare
//     agbotParseError, loggare l'email come non riconosciuta
//
// Quando Andrei fornisce un sample email reale, implementare parseAgbotEmail()
// calibrando i pattern sul formato effettivo (mittente, subject, body).
// =============================================================================

// Chiama dal loop() ogni EMAIL_POLL_INTERVAL_MS quando WiFi è connesso
void agbotEmailCheck();
