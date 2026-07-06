#include "imap_raw.h"
#include "config.h"
#include "ntp_time.h"
#include <WiFiClientSecure.h>
#include <Arduino.h>
#include <time.h>

// ---------------------------------------------------------------------------
// Raw IMAP/TLS client — bypassa ESP Mail Client e i suoi bug con Gmail.
// Usa UID SEARCH + UID FETCH per evitare instabilità sequence numbers Gmail.
// ---------------------------------------------------------------------------

#define IMAP_TIMEOUT_MS        8000   // per-riga
#define IMAP_TOTAL_TIMEOUT_MS 25000   // intera sessione fetch — protegge il loop principale
#define MAX_UIDS          40
#define MAX_LINE          512

static int _lastUID = -1;   // -1 = prima run, skip tutto

// ---------------------------------------------------------------------------
// Helpers I/O
// ---------------------------------------------------------------------------

static bool _readLine(WiFiClientSecure& c, char* buf, int bufLen) {
    int i = 0;
    uint32_t t = millis();
    while (millis() - t < IMAP_TIMEOUT_MS) {
        if (c.available()) {
            char ch = c.read();
            if (ch == '\r') continue;
            if (ch == '\n') { buf[i] = '\0'; return true; }
            if (i < bufLen - 1) buf[i++] = ch;
        }
    }
    buf[i] = '\0';
    return false;   // timeout
}

// Manda una riga IMAP e attende la risposta tagged "A<tag> OK" o "... NO/BAD".
// Ritorna true se OK, false altrimenti.
static int _tag = 1;

static bool _send(WiFiClientSecure& c, const char* cmd, char* replyBuf = nullptr, int replyLen = 0) {
    char line[64];
    snprintf(line, sizeof(line), "A%03d ", _tag++);
    c.print(line);
    c.println(cmd);

    // Leggi finché troviamo la tagged response
    char tagPrefix[8];
    snprintf(tagPrefix, sizeof(tagPrefix), "A%03d", _tag - 1);

    char buf[MAX_LINE];
    for (int attempt = 0; attempt < 80; attempt++) {
        if (!_readLine(c, buf, sizeof(buf))) return false;
        // replyBuf riceve SOLO l'ultima riga untagged (*) — non è un accumulatore.
        // Sufficiente per chiamanti che cercano un'unica risposta (es. CAPABILITY).
        if (replyBuf && replyLen > 0 && buf[0] == '*') {
            strncpy(replyBuf, buf, replyLen - 1);
            replyBuf[replyLen - 1] = '\0';
        }
        if (strncmp(buf, tagPrefix, strlen(tagPrefix)) == 0) {
            // "A001 OK ..." o "A001 NO ..."
            const char* rest = buf + strlen(tagPrefix) + 1;
            return (strncmp(rest, "OK", 2) == 0);
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Parsing helpers
// ---------------------------------------------------------------------------

static void _extractSubject(const char* headerBlock, String& out) {
    out = "";
    const char* p = headerBlock;
    while (*p) {
        // Cerca "Subject:" case-insensitive
        if (strncasecmp(p, "Subject:", 8) == 0) {
            p += 8;
            while (*p == ' ') p++;  // skip spazi
            // Leggi fino a \r\n non seguiti da spazio (folding)
            char sub[128] = {};
            int j = 0;
            while (*p && *p != '\r' && *p != '\n' && j < 127) sub[j++] = *p++;
            out = String(sub);
            return;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

// ---------------------------------------------------------------------------
// imapFetchRecent
// ---------------------------------------------------------------------------

int imapFetchRecent(IMAPEmailCB onEmail, const char* fromFilter,
                    const char* notFromFilter) {
    const uint32_t t0 = millis();

    WiFiClientSecure c;
    c.setInsecure();    // no cert check — rete locale fidata
    c.setTimeout(10);

    _tag = 1;

    if (!c.connect(EMAIL_IMAP_HOST, EMAIL_IMAP_PORT)) {
        Serial.println("[IMAP-RAW] Connessione fallita");
        return -1;
    }

    // Greeting
    char buf[MAX_LINE];
    if (!_readLine(c, buf, sizeof(buf))) { c.stop(); return -1; }
    Serial.println(String("[IMAP-RAW] << ") + buf);
    if (strstr(buf, "* OK") == nullptr && strstr(buf, "* PREAUTH") == nullptr) {
        c.stop(); return -1;
    }

    // LOGIN
    {
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "LOGIN \"%s\" \"%s\"",
                 EMAIL_ADDRESS, EMAIL_APP_PASSWORD);
        if (!_send(c, cmd)) {
            Serial.println("[IMAP-RAW] LOGIN fallito");
            c.stop(); return -1;
        }
    }

    // SELECT INBOX
    if (!_send(c, "SELECT INBOX")) {
        Serial.println("[IMAP-RAW] SELECT INBOX fallito");
        _send(c, "LOGOUT"); c.stop(); return -1;
    }

    // UID SEARCH — usa SINCE ieri se NTP sync, altrimenti ALL
    String searchCriteria;
    if (ntpIsSynced()) {
        time_t t = time(nullptr) - 86400UL;
        struct tm tm;
        gmtime_r(&t, &tm);
        static const char* months[] = {
            "Jan","Feb","Mar","Apr","May","Jun",
            "Jul","Aug","Sep","Oct","Nov","Dec"
        };
        char since[32];
        snprintf(since, sizeof(since), "SINCE %02d-%s-%04d",
                 tm.tm_mday, months[tm.tm_mon], 1900 + tm.tm_year);
        searchCriteria = String("UID SEARCH ") + since;
    } else {
        searchCriteria = "UID SEARCH ALL";
    }
    // Filtro mittente: solo le email del mittente configurato vengono
    // processate e cancellate — le altre (es. Gasbot) restano intatte.
    if (fromFilter && fromFilter[0]) {
        searchCriteria += String(" FROM \"") + fromFilter + "\"";
    }
    // Esclusione mittente AgBot: mai toccare le email livello, anche se i
    // due mittenti si sovrappongono (test con sample dallo stesso account).
    if (notFromFilter && notFromFilter[0]) {
        searchCriteria += String(" NOT FROM \"") + notFromFilter + "\"";
    }

    // Manda SEARCH e raccoglie la linea "* SEARCH ..."
    int uids[MAX_UIDS];
    int uidCount = 0;

    {
        char tagStr[8];
        snprintf(tagStr, sizeof(tagStr), "A%03d", _tag);
        char cmdLine[160];
        snprintf(cmdLine, sizeof(cmdLine), "A%03d %s", _tag++, searchCriteria.c_str());
        c.println(cmdLine);

        // Leggi le risposte
        for (int attempt = 0; attempt < 80; attempt++) {
            if (millis() - t0 > IMAP_TOTAL_TIMEOUT_MS) {
                Serial.println("[IMAP-RAW] Timeout complessivo, abort poll");
                c.stop(); return 0;
            }
            if (!_readLine(c, buf, sizeof(buf))) break;
            if (strncmp(buf, "* SEARCH", 8) == 0) {
                // Parsa "* SEARCH uid1 uid2 ..."
                char* p = buf + 8;
                while (*p) {
                    while (*p == ' ') p++;
                    if (*p >= '1' && *p <= '9') {
                        int uid = atoi(p);
                        if (uid > 0 && uidCount < MAX_UIDS)
                            uids[uidCount++] = uid;
                        while (*p >= '0' && *p <= '9') p++;
                    } else break;
                }
            }
            if (strncmp(buf, tagStr, strlen(tagStr)) == 0) break;
        }
    }

    Serial.printf("[IMAP-RAW] UID SEARCH: %d risultati\n", uidCount);

    if (uidCount == 0) {
        _send(c, "LOGOUT"); c.stop();
        return 0;
    }

    // Prima esecuzione: inizializza _lastUID e salta
    if (_lastUID == -1) {
        for (int i = 0; i < uidCount; i++)
            if (uids[i] > _lastUID) _lastUID = uids[i];
        Serial.printf("[IMAP-RAW] Prima run: skip, lastUID=%d\n", _lastUID);
        _send(c, "LOGOUT"); c.stop();
        return 0;
    }

    // Processa solo UID > _lastUID
    int processed = 0;
    int newMaxUID = _lastUID;

    for (int i = 0; i < uidCount; i++) {
        if (millis() - t0 > IMAP_TOTAL_TIMEOUT_MS) {
            Serial.println("[IMAP-RAW] Timeout complessivo, abort poll");
            break;
        }

        int uid = uids[i];
        if (uid <= _lastUID) continue;

        // UID FETCH <uid> BODY.PEEK[HEADER.FIELDS (SUBJECT)]
        {
            char tagStr[8];
            snprintf(tagStr, sizeof(tagStr), "A%03d", _tag);
            char fetchCmd[80];
            snprintf(fetchCmd, sizeof(fetchCmd),
                     "A%03d UID FETCH %d BODY.PEEK[HEADER.FIELDS (SUBJECT)]",
                     _tag++, uid);
            c.println(fetchCmd);
        }

        // Raccoglie il literal {N} seguito dal corpo header
        String subjectLine = "";
        bool inLiteral = false;
        int literalLen = 0;
        char headerBuf[256] = {};
        int headerPos = 0;

        char tagStr[8];
        snprintf(tagStr, sizeof(tagStr), "A%03d", _tag - 1);

        for (int attempt = 0; attempt < 60; attempt++) {
            if (millis() - t0 > IMAP_TOTAL_TIMEOUT_MS) break;
            if (!_readLine(c, buf, sizeof(buf))) break;

            if (!inLiteral) {
                // Cerca {N} in questa linea
                char* lb = strchr(buf, '{');
                if (lb) {
                    literalLen = atoi(lb + 1);
                    if (literalLen <= 0 || literalLen >= (int)sizeof(headerBuf)) {
                        Serial.printf("[IMAP-RAW] literal length anomalo (%d), skip messaggio\n", literalLen);
                        break;
                    }
                    inLiteral = true;
                    headerPos = 0;
                    memset(headerBuf, 0, sizeof(headerBuf));
                    // Leggi letteralmente literalLen byte
                    int remaining = literalLen;
                    uint32_t t0 = millis();
                    while (remaining > 0 && millis() - t0 < IMAP_TIMEOUT_MS) {
                        if (c.available()) {
                            char ch = c.read();
                            if (headerPos < (int)sizeof(headerBuf) - 1)
                                headerBuf[headerPos++] = ch;
                            remaining--;
                        }
                    }
                    headerBuf[headerPos] = '\0';
                    _extractSubject(headerBuf, subjectLine);
                    inLiteral = false;
                }
            }

            if (strncmp(buf, tagStr, strlen(tagStr)) == 0) break;
        }

        if (subjectLine.length() == 0) {
            Serial.printf("[IMAP-RAW] UID %d: subject vuoto, skip\n", uid);
        } else {
            Serial.printf("[IMAP-RAW] UID %d subject: '%s'\n", uid, subjectLine.c_str());
            onEmail(uid, subjectLine);
        }

        // UID STORE +FLAGS (\Deleted)
        {
            char storeCmd[64];
            snprintf(storeCmd, sizeof(storeCmd),
                     "UID STORE %d +FLAGS (\\Deleted)", uid);
            _send(c, storeCmd);
        }

        if (uid > newMaxUID) newMaxUID = uid;
        processed++;
    }

    _lastUID = newMaxUID;

    // EXPUNGE per rimuovere definitivamente i \Deleted
    if (processed > 0) _send(c, "EXPUNGE");

    _send(c, "LOGOUT");
    c.stop();
    return processed;
}

// ---------------------------------------------------------------------------
// imapDeleteBefore — cancella email precedenti a beforeDate ("DD-Mon-YYYY")
// ---------------------------------------------------------------------------

int imapDeleteBefore(const char* beforeDate) {
    WiFiClientSecure c;
    c.setInsecure();
    c.setTimeout(10);

    _tag = 1;

    if (!c.connect(EMAIL_IMAP_HOST, EMAIL_IMAP_PORT)) {
        Serial.println("[IMAP-RAW] deleteBefore: connessione fallita");
        return -1;
    }

    char buf[MAX_LINE];
    if (!_readLine(c, buf, sizeof(buf))) { c.stop(); return -1; }
    if (strstr(buf, "* OK") == nullptr && strstr(buf, "* PREAUTH") == nullptr) {
        c.stop(); return -1;
    }

    {
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "LOGIN \"%s\" \"%s\"",
                 EMAIL_ADDRESS, EMAIL_APP_PASSWORD);
        if (!_send(c, cmd)) { c.stop(); return -1; }
    }

    if (!_send(c, "SELECT INBOX")) { _send(c, "LOGOUT"); c.stop(); return -1; }

    // UID SEARCH BEFORE <date>
    int uids[MAX_UIDS];
    int uidCount = 0;

    {
        char tagStr[8];
        snprintf(tagStr, sizeof(tagStr), "A%03d", _tag);
        char cmdLine[64];
        snprintf(cmdLine, sizeof(cmdLine), "A%03d UID SEARCH BEFORE %s", _tag++, beforeDate);
        c.println(cmdLine);

        for (int attempt = 0; attempt < 80; attempt++) {
            if (!_readLine(c, buf, sizeof(buf))) break;
            if (strncmp(buf, "* SEARCH", 8) == 0) {
                char* p = buf + 8;
                while (*p) {
                    while (*p == ' ') p++;
                    if (*p >= '1' && *p <= '9') {
                        int uid = atoi(p);
                        if (uid > 0 && uidCount < MAX_UIDS)
                            uids[uidCount++] = uid;
                        while (*p >= '0' && *p <= '9') p++;
                    } else break;
                }
            }
            if (strncmp(buf, tagStr, strlen(tagStr)) == 0) break;
        }
    }

    Serial.printf("[IMAP-RAW] deleteBefore %s: %d email trovate\n", beforeDate, uidCount);

    int deleted = 0;
    for (int i = 0; i < uidCount; i++) {
        char storeCmd[64];
        snprintf(storeCmd, sizeof(storeCmd),
                 "UID STORE %d +FLAGS (\\Deleted)", uids[i]);
        if (_send(c, storeCmd)) deleted++;
    }

    if (deleted > 0) _send(c, "EXPUNGE");

    _send(c, "LOGOUT");
    c.stop();
    return deleted;
}

// ---------------------------------------------------------------------------
// imapFetchRecentWithBody — fetcha Subject + corpo TEXT (max 2KB) per email AgBot.
// Usa _agbotLastUID separato: completamente indipendente da imapFetchRecent.
// ---------------------------------------------------------------------------

static int _agbotLastUID = -1;

// Static per evitare 2KB di pressione sullo stack FreeRTOS (~8KB totale per il task main).
static char _agbotEmailBuf[2048];

// ---------------------------------------------------------------------------
// _fetchLiteralItem — invia UID FETCH <uid> <item> e legge il literal nella
// risposta in `out`. Se il literal eccede outSize, i byte in eccesso vengono
// letti e scartati (drain) per mantenere il protocollo in sync.
// Ritorna true se un literal è stato letto.
// ---------------------------------------------------------------------------
static bool _fetchLiteralItem(WiFiClientSecure& c, int uid, const char* item,
                              char* out, int outSize,
                              char* line, int lineSize, uint32_t t0) {
    char tagStr[8];
    snprintf(tagStr, sizeof(tagStr), "A%03d", _tag);
    {
        char fetchCmd[128];
        snprintf(fetchCmd, sizeof(fetchCmd), "A%03d UID FETCH %d %s", _tag++, uid, item);
        c.println(fetchCmd);
    }

    memset(out, 0, outSize);
    int bufPos = 0;
    bool literalRead = false;

    for (int attempt = 0; attempt < 60; attempt++) {
        if (millis() - t0 > IMAP_TOTAL_TIMEOUT_MS) break;
        if (!_readLine(c, line, lineSize)) break;

        if (!literalRead) {
            char* lb = strchr(line, '{');
            if (lb) {
                int literalLen = atoi(lb + 1);
                if (literalLen > 0) {
                    int remaining = literalLen;
                    uint32_t tRead = millis();
                    while (remaining > 0 && millis() - tRead < IMAP_TIMEOUT_MS) {
                        if (c.available()) {
                            char ch = c.read();
                            if (bufPos < outSize - 1) out[bufPos++] = ch;
                            remaining--;   // oltre outSize: drain, byte scartato
                        }
                    }
                    out[bufPos] = '\0';
                    literalRead = true;
                }
            }
        }

        if (strncmp(line, tagStr, strlen(tagStr)) == 0) break;
    }
    return literalRead;
}

int imapFetchRecentWithBody(IMAPEmailWithBodyCB onEmail, const char* fromFilter) {
    const uint32_t t0 = millis();

    WiFiClientSecure c;
    c.setInsecure();
    c.setTimeout(10);

    _tag = 1;

    if (!c.connect(EMAIL_IMAP_HOST, EMAIL_IMAP_PORT)) {
        Serial.println("[IMAP-RAW] AgBot: connessione fallita");
        return -1;
    }

    char buf[MAX_LINE];
    if (!_readLine(c, buf, sizeof(buf))) { c.stop(); return -1; }
    if (strstr(buf, "* OK") == nullptr && strstr(buf, "* PREAUTH") == nullptr) {
        c.stop(); return -1;
    }

    {
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "LOGIN \"%s\" \"%s\"",
                 EMAIL_ADDRESS, EMAIL_APP_PASSWORD);
        if (!_send(c, cmd)) {
            Serial.println("[IMAP-RAW] AgBot: LOGIN fallito");
            c.stop(); return -1;
        }
    }

    if (!_send(c, "SELECT INBOX")) {
        _send(c, "LOGOUT"); c.stop(); return -1;
    }

    // Build search criteria
    char searchCmd[128];
    if (ntpIsSynced()) {
        time_t t = time(nullptr) - 86400UL;
        struct tm tm;
        gmtime_r(&t, &tm);
        static const char* months[] = {
            "Jan","Feb","Mar","Apr","May","Jun",
            "Jul","Aug","Sep","Oct","Nov","Dec"
        };
        char since[32];
        snprintf(since, sizeof(since), "%02d-%s-%04d",
                 tm.tm_mday, months[tm.tm_mon], 1900 + tm.tm_year);
        if (fromFilter && fromFilter[0])
            snprintf(searchCmd, sizeof(searchCmd),
                     "A%03d UID SEARCH SINCE %s FROM \"%s\"", _tag++, since, fromFilter);
        else
            snprintf(searchCmd, sizeof(searchCmd),
                     "A%03d UID SEARCH SINCE %s", _tag++, since);
    } else {
        if (fromFilter && fromFilter[0])
            snprintf(searchCmd, sizeof(searchCmd),
                     "A%03d UID SEARCH ALL FROM \"%s\"", _tag++, fromFilter);
        else
            snprintf(searchCmd, sizeof(searchCmd),
                     "A%03d UID SEARCH ALL", _tag++);
    }

    int uids[MAX_UIDS];
    int uidCount = 0;

    {
        char tagStr[8];
        snprintf(tagStr, sizeof(tagStr), "A%03d", _tag - 1);
        c.println(searchCmd);

        for (int attempt = 0; attempt < 80; attempt++) {
            if (millis() - t0 > IMAP_TOTAL_TIMEOUT_MS) { c.stop(); return 0; }
            if (!_readLine(c, buf, sizeof(buf))) break;
            if (strncmp(buf, "* SEARCH", 8) == 0) {
                char* p = buf + 8;
                while (*p) {
                    while (*p == ' ') p++;
                    if (*p >= '1' && *p <= '9') {
                        int uid = atoi(p);
                        if (uid > 0 && uidCount < MAX_UIDS) uids[uidCount++] = uid;
                        while (*p >= '0' && *p <= '9') p++;
                    } else break;
                }
            }
            if (strncmp(buf, tagStr, strlen(tagStr)) == 0) break;
        }
    }

    Serial.printf("[IMAP-RAW] AgBot UID SEARCH: %d risultati\n", uidCount);

    if (uidCount == 0) { _send(c, "LOGOUT"); c.stop(); return 0; }

    // NB: nessuno skip alla prima run — le email AgBot processate vengono
    // cancellate, quindi tutto ciò che il SEARCH trova (filtrato FROM, SINCE
    // 24h) è per definizione non ancora processato. Gli eventi livello sono
    // idempotenti: rielaborarli dopo un reboot è sicuro.
    if (_agbotLastUID == -1) _agbotLastUID = 0;

    int processed = 0;
    int newMaxUID = _agbotLastUID;

    for (int i = 0; i < uidCount; i++) {
        if (millis() - t0 > IMAP_TOTAL_TIMEOUT_MS) {
            Serial.println("[IMAP-RAW] AgBot: timeout complessivo, abort");
            break;
        }

        int uid = uids[i];
        if (uid <= _agbotLastUID) continue;

        // Fetch 1: solo l'header Subject (literal piccolo, sempre completo).
        // Fetch 2: BODY.PEEK[TEXT]<0.2048> — SOLO il corpo, senza gli header.
        //   Gli header Gmail reali (DKIM/ARC/Received) superano da soli i 2KB:
        //   con BODY.PEEK[]<0.2048> il body non entrava mai nella finestra.
        //   BODY.PEEK non marca il messaggio come letto.
        char hdrBuf[192];
        bool hdrRead = _fetchLiteralItem(c, uid,
                            "BODY.PEEK[HEADER.FIELDS (SUBJECT)]",
                            hdrBuf, sizeof(hdrBuf), buf, sizeof(buf), t0);

        bool bodyRead = _fetchLiteralItem(c, uid,
                            "BODY.PEEK[TEXT]<0.2048>",
                            _agbotEmailBuf, sizeof(_agbotEmailBuf),
                            buf, sizeof(buf), t0);

        String subject, body;
        if (hdrRead) _extractSubject(hdrBuf, subject);
        if (bodyRead) body = String(_agbotEmailBuf);

        if (bodyRead || hdrRead) {
            Serial.printf("[IMAP-RAW] AgBot UID %d sub: '%s' body: %d byte\n",
                          uid, subject.c_str(), body.length());
            onEmail(uid, subject, body);
        } else {
            Serial.printf("[IMAP-RAW] AgBot UID %d: nessun literal letto, skip\n", uid);
        }

        {
            char storeCmd[64];
            snprintf(storeCmd, sizeof(storeCmd), "UID STORE %d +FLAGS (\\Deleted)", uid);
            _send(c, storeCmd);
        }

        if (uid > newMaxUID) newMaxUID = uid;
        processed++;
    }

    _agbotLastUID = newMaxUID;

    if (processed > 0) _send(c, "EXPUNGE");

    _send(c, "LOGOUT");
    c.stop();
    return processed;
}
