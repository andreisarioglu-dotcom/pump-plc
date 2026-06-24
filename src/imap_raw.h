#pragma once
#include <Arduino.h>

// Client IMAP minimale su TLS — bypassa ESP Mail Client e i suoi bug con Gmail.
// Usa UID SEARCH + UID FETCH per evitare instabilità dei sequence numbers di Gmail.

// Callback chiamata per ogni email trovata: (uid, subject)
typedef void (*IMAPEmailCB)(int uid, const String& subject);

// Cerca email recenti (SINCE ieri se NTP sync, altrimenti ultime 20).
// Chiama onEmail per ognuna. Dopo il callback l'email viene marcata \Deleted.
// Ritorna numero email trovate, -1 se errore di connessione/auth.
int imapFetchRecent(IMAPEmailCB onEmail);

// Elimina tutte le email prima di beforeDate (formato "DD-Mon-YYYY").
// Richiede NTP sincronizzato.
int imapDeleteBefore(const char* beforeDate);
