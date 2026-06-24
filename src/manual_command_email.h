#pragma once

// =============================================================================
// STUB — Task 8
//
// Questo modulo gestirà:
//  IMAP: polling email da EMAIL_OWNER per comandi manuali
//    Comandi riconosciuti (case-insensitive, nel subject o nel body):
//      PUMP ON   → force pump ON, entra MANUAL
//      PUMP OFF  → force pump OFF, entra MANUAL
//      PUMP AUTO → torna AUTO
//      STATUS    → solo resoconto, nessuna azione
//    Risposta email SEMPRE inviata (anche per comandi non riconosciuti)
//
//  SMTP: invio resoconto/allarmi a EMAIL_OWNER
//    Contenuto resoconto: stato pompa, modalità, ultimo AgBot, RSSI, uptime,
//    errori attivi.
// =============================================================================

void manualCommandEmailCheck();

// Elimina tutte le email più vecchie di 30 giorni dalla casella.
// Richiede NTP sincronizzato. Su Gmail le email vanno in Trash.
void deleteOldEmails();

void sendStatusEmail(const char* context);
