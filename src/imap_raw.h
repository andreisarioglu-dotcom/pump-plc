#pragma once
#include <Arduino.h>

// Client IMAP minimale su TLS — bypassa ESP Mail Client e i suoi bug con Gmail.
// Usa UID SEARCH + UID FETCH per evitare instabilità dei sequence numbers di Gmail.

// Callback chiamata per ogni email trovata: (uid, subject)
typedef void (*IMAPEmailCB)(int uid, const String& subject);

// Cerca email recenti (SINCE ieri se NTP sync, altrimenti ultime 20).
// Chiama onEmail per ognuna. Dopo il callback l'email viene marcata \Deleted.
// fromFilter: se non null/vuoto, aggiunge FROM "<fromFilter>" al UID SEARCH —
// solo le email di quel mittente vengono processate E cancellate (le altre
// restano intatte, es. le email Gasbot per imapFetchRecentWithBody).
// notFromFilter: se non null/vuoto, aggiunge NOT FROM "<notFromFilter>" —
// esclude le email del mittente AgBot anche quando i due filtri si
// sovrappongono (es. durante i test con sample inviati dallo stesso account).
// Ritorna numero email trovate, -1 se errore di connessione/auth.
int imapFetchRecent(IMAPEmailCB onEmail, const char* fromFilter = nullptr,
                    const char* notFromFilter = nullptr);

// Elimina tutte le email prima di beforeDate (formato "DD-Mon-YYYY").
// Richiede NTP sincronizzato.
int imapDeleteBefore(const char* beforeDate);

// Callback con subject + body (primi 2KB del messaggio) per email AgBot.
typedef void (*IMAPEmailWithBodyCB)(int uid, const String& subject, const String& body);

// Come imapFetchRecent ma fetcha BODY.PEEK[]<0.2048> (header+body, max 2KB).
// Usa _agbotLastUID separato da _lastUID — completamente indipendente da imapFetchRecent.
// fromFilter: se non null, aggiunge FROM "<fromFilter>" al criterio UID SEARCH.
// Ritorna numero email processate, -1 se errore.
int imapFetchRecentWithBody(IMAPEmailWithBodyCB onEmail, const char* fromFilter = nullptr);
