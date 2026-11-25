#pragma once
#include <Arduino.h>

// =============================================================================
// Raw SMTP client su TLS implicito (porta 465, Gmail SMTPS).
// Stesso approccio di imap_raw: protocollo a mano su WiFiClientSecure,
// nessuna dipendenza da ESP Mail Client.
//
// Bloccante: max ~25s (SMTP_TOTAL_TIMEOUT_MS) — chiamare SOLO dal loop
// principale e MAI nello stesso ciclo di una sessione IMAP (WDT 30s).
// Usare la coda di manual_command_email (queueNotificationEmail) invece
// di chiamare direttamente questa funzione dai callback.
// =============================================================================

// Invia una email di testo semplice a `to`. Ritorna true se accettata (250).
bool smtpSendMail(const char* to, const char* subject, const String& body);
