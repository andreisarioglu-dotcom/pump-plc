#include "smtp_raw.h"
#include "config.h"
#include "store.h"
#include <WiFiClientSecure.h>
#include <WiFi.h>

// ---------------------------------------------------------------------------
// Raw SMTP/TLS client — vedi smtp_raw.h.
// Flusso: 220 greeting → EHLO → AUTH LOGIN (base64) → MAIL FROM → RCPT TO
//         → DATA → headers+body → "." → QUIT
// ---------------------------------------------------------------------------

#define SMTP_LINE_TIMEOUT_MS   8000
#define SMTP_TOTAL_TIMEOUT_MS 25000   // WDT 30s — stesso margine di IMAP_TOTAL_TIMEOUT_MS
#define SMTP_MAX_LINE           256

static uint32_t _t0;   // inizio sessione (budget totale)

static bool _timeUp() { return millis() - _t0 > SMTP_TOTAL_TIMEOUT_MS; }

// Legge una riga di risposta. Ritorna false su timeout.
static bool _readLine(WiFiClientSecure& c, char* buf, int bufLen) {
    int i = 0;
    uint32_t t = millis();
    while (millis() - t < SMTP_LINE_TIMEOUT_MS && !_timeUp()) {
        if (c.available()) {
            char ch = c.read();
            if (ch == '\r') continue;
            if (ch == '\n') { buf[i] = '\0'; return true; }
            if (i < bufLen - 1) buf[i++] = ch;
        }
    }
    buf[i] = '\0';
    return false;
}

// Legge la risposta SMTP (gestisce multi-riga "250-...") e verifica che il
// codice a 3 cifre corrisponda a `expect`.
static bool _expect(WiFiClientSecure& c, int expect) {
    char buf[SMTP_MAX_LINE];
    for (int i = 0; i < 20; i++) {
        if (!_readLine(c, buf, sizeof(buf))) {
            Serial.printf("[SMTP] timeout in attesa di %d (nessuna risposta)\n", expect);
            return false;
        }
        Serial.println(String("[SMTP] << ") + buf);
        if (strlen(buf) < 4) continue;
        // "NNN " = riga finale, "NNN-" = continuazione
        if (buf[3] == ' ') {
            int code = atoi(buf);
            if (code != expect)
                Serial.printf("[SMTP] atteso %d, ricevuto: %s\n", expect, buf);
            return code == expect;
        }
    }
    return false;
}

static bool _cmd(WiFiClientSecure& c, const char* line, int expect,
                 bool logLine = true) {
    Serial.println(logLine ? (String("[SMTP] >> ") + line)
                           : String("[SMTP] >> <credentials>"));
    c.print(line);
    c.print("\r\n");
    return _expect(c, expect);
}

// Base64 encoder minimale (per AUTH LOGIN)
static String _b64(const char* in) {
    static const char tbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    String out;
    int len = strlen(in);
    out.reserve(((len + 2) / 3) * 4);
    for (int i = 0; i < len; i += 3) {
        uint32_t n = ((uint32_t)(uint8_t)in[i]) << 16;
        if (i + 1 < len) n |= ((uint32_t)(uint8_t)in[i + 1]) << 8;
        if (i + 2 < len) n |= (uint8_t)in[i + 2];
        out += tbl[(n >> 18) & 63];
        out += tbl[(n >> 12) & 63];
        out += (i + 1 < len) ? tbl[(n >> 6) & 63] : '=';
        out += (i + 2 < len) ? tbl[n & 63] : '=';
    }
    return out;
}

bool smtpSendMail(const char* to, const char* subject, const String& body) {
    if (WiFi.status() != WL_CONNECTED) return false;
    _t0 = millis();

    Serial.printf("[SMTP] Connessione a %s:%d (heap %u)...\n",
                  EMAIL_SMTP_HOST, EMAIL_SMTP_PORT, ESP.getFreeHeap());

    WiFiClientSecure c;
    c.setInsecure();
    c.setTimeout(10);
    c.setHandshakeTimeout(12);

    if (!c.connect(EMAIL_SMTP_HOST, EMAIL_SMTP_PORT)) {
        Serial.println("[SMTP] Connessione/handshake TLS fallita");
        return false;
    }
    Serial.println("[SMTP] TLS OK, attendo greeting...");

    bool ok = false;
    char line[192];

    do {
        if (!_expect(c, 220)) break;                       // greeting
        if (!_cmd(c, "EHLO pump-plc", 250)) break;
        if (!_cmd(c, "AUTH LOGIN", 334)) break;
        if (!_cmd(c, _b64(credEmail().c_str()).c_str(), 334, false)) break;
        if (!_cmd(c, _b64(credEmailPass().c_str()).c_str(), 235, false)) {
            Serial.println("[SMTP] AUTH fallita (app password?)");
            break;
        }
        snprintf(line, sizeof(line), "MAIL FROM:<%s>", credEmail().c_str());
        if (!_cmd(c, line, 250)) break;
        snprintf(line, sizeof(line), "RCPT TO:<%s>", to);
        if (!_cmd(c, line, 250)) break;
        if (!_cmd(c, "DATA", 354)) break;

        // Messaggio completo composto in RAM e inviato con UNA scrittura:
        // decine di print() separate (un record TLS per riga) causavano
        // connection reset (-80) da Gmail durante la fase DATA.
        String msg;
        msg.reserve(body.length() + 200);
        msg += "From: PUMP-PLC <" + credEmail() + ">\r\n";
        msg += "To: <"; msg += to; msg += ">\r\n";
        msg += "Subject: "; msg += subject; msg += "\r\n";
        msg += "MIME-Version: 1.0\r\n";
        msg += "Content-Type: text/plain; charset=utf-8\r\n";
        msg += "\r\n";
        {
            int start = 0;
            while (start <= (int)body.length()) {
                int nl = body.indexOf('\n', start);
                String l = (nl < 0) ? body.substring(start)
                                    : body.substring(start, nl);
                l.replace("\r", "");
                if (l.startsWith(".")) msg += ".";   // dot-stuffing
                msg += l;
                msg += "\r\n";
                if (nl < 0) break;
                start = nl + 1;
            }
        }
        msg += ".\r\n";

        size_t written = c.print(msg);
        Serial.printf("[SMTP] >> DATA body: %u/%u byte scritti\n",
                      (unsigned)written, (unsigned)msg.length());
        if (written != msg.length()) break;
        if (!_expect(c, 250)) break;

        _cmd(c, "QUIT", 221);   // best effort
        ok = true;
    } while (false);

    c.stop();
    Serial.printf("[SMTP] Invio a %s: %s (%lums)\n",
                  to, ok ? "OK" : "FALLITO", millis() - _t0);
    return ok;
}
