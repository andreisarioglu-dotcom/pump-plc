#pragma once
#include <Arduino.h>

// =============================================================================
// Comandi manuali via email (IMAP) + risposte (SMTP, TODO Task 8)
//
// Comandi riconosciuti (subject, case-insensitive): on / off / auto / status
// Vengono accettati SOLO dal mittente configurato (NVS "email"/"cmd_from",
// default EMAIL_OWNER di config.h) — configurabile dalla dashboard web.
// =============================================================================

// Carica il mittente autorizzato da NVS (chiamare in setup()).
void manualCommandEmailInit();

void manualCommandEmailCheck();

// Mittente autorizzato per i comandi (match substring sul From IMAP).
String manualCmdGetSender();
bool   manualCmdSetSender(const String& sender);   // valida + salva in NVS

// Elimina tutte le email più vecchie di 30 giorni dalla casella.
// Richiede NTP sincronizzato. Su Gmail le email vanno in Trash.
void deleteOldEmails();

void sendStatusEmail(const char* context);
