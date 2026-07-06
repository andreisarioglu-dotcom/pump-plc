#include "agbot_email_parser.h"
#include "imap_raw.h"
#include "system_health.h"
#include "pump_controller.h"
#include "alarm_io.h"
#include "manual_command_email.h"
#include "ntp_time.h"
#include "config.h"
#include <Arduino.h>
#include <Preferences.h>
#include <ctype.h>

static Preferences   _prefs;
static int           _lastValue    = -1;
static unsigned long _lastEventMs  = 0;
// millis() quando AgBot ha acceso la pompa l'ultima volta; 0 se pompa OFF da AgBot
static unsigned long _agbotPumpOnMs = 0;

static int _lowPct   = 60;
static int _highPct  = 71;
static int _maxHours = 4;

// Dominio/indirizzo mittente AgBot (NVS "email"/"agbot_from",
// default AGBOT_SENDER_DOMAIN di config.h) — configurabile via web
static String _agbotSender;

// ---------------------------------------------------------------------------
// NVS helpers
// ---------------------------------------------------------------------------

static void _loadPrefs() {
    _prefs.begin("agbot", true);
    int low  = _prefs.getInt("low_pct",    60);
    int high = _prefs.getInt("high_pct",   71);
    int maxH = _prefs.getInt("pump_max_h",  4);
    _prefs.end();

    if (low >= 1 && low <= 99 && high >= 1 && high <= 99 && low < high &&
        maxH >= 1 && maxH <= 72) {
        _lowPct   = low;
        _highPct  = high;
        _maxHours = maxH;
    }

    _prefs.begin("email", true);
    _agbotSender = _prefs.getString("agbot_from", "");
    _prefs.end();
    if (_agbotSender.length() == 0) _agbotSender = AGBOT_SENDER_DOMAIN;
}

String agbotGetSenderDomain() { return _agbotSender; }

bool agbotSetSenderDomain(const String& sender) {
    String s = sender;
    s.trim();
    if (s.length() < 3 || s.length() > 64 || s.indexOf('"') >= 0) return false;
    _agbotSender = s;
    _prefs.begin("email", false);
    _prefs.putString("agbot_from", _agbotSender);
    _prefs.end();
    Serial.printf("[AgBot] Nuovo mittente AgBot: '%s'\n", _agbotSender.c_str());
    return true;
}

// ---------------------------------------------------------------------------
// Percentage extraction
//
// Formato email Gasbot reale (confermato 2026-07-06, notification@gasbot.io):
//   Subject: "Agbot Notification"   (nessuna %)
//   Body:    "Agbot Liquid Monitor: <nome> fill level has crossed 87%
//             threshold and is now 88%"
//
// Il body contiene DUE percentuali: la soglia attraversata (87%) e il livello
// attuale (88%). Solo "is now NN%" è il livello reale → strategia:
//   1. ancora "is now" (case-insensitive): prima % nei 40 char successivi
//   2. fallback: ULTIMA occorrenza di \d+(\.\d+)?\s*% (subject, poi body)
// Prima dell'estrazione il testo viene ripulito dal quoted-printable
// (soft line break "=\r\n" può spezzare il numero a metà).
// ---------------------------------------------------------------------------

// Decodifica quoted-printable minimale in-place: rimuove i soft line break
// "=\r\n" / "=\n" e decodifica le sequenze =XX (es. =3D → '=', =20 → ' ').
static void _decodeQuotedPrintable(char* s) {
    char* r = s;   // read
    char* w = s;   // write
    while (*r) {
        if (*r == '=') {
            if (r[1] == '\r' && r[2] == '\n') { r += 3; continue; }   // soft break CRLF
            if (r[1] == '\n')                 { r += 2; continue; }   // soft break LF
            if (isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {
                char hex[3] = { r[1], r[2], 0 };
                *w++ = (char)strtol(hex, nullptr, 16);
                r += 3;
                continue;
            }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

// strcasestr portabile (non garantito da newlib)
static const char* _stristr(const char* haystack, const char* needle) {
    if (!haystack || !needle || !*needle) return nullptr;
    size_t nlen = strlen(needle);
    for (const char* p = haystack; *p; p++) {
        if (strncasecmp(p, needle, nlen) == 0) return p;
    }
    return nullptr;
}

// Prima percentuale (0-100) entro maxChars dall'inizio di text; -1 se assente.
static int _scanFirstPctWithin(const char* text, int maxChars) {
    const char* p = text;
    const char* end = text + maxChars;
    while (*p && p < end) {
        if (*p >= '0' && *p <= '9') {
            float val = 0;
            while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; }
            if (*p == '.') {
                p++;
                float frac = 0, div = 10;
                while (*p >= '0' && *p <= '9') { frac += (*p - '0') / div; div *= 10; p++; }
                val += frac;
            }
            const char* afterNum = p;
            while (*p == ' ') p++;
            if (*p == '%') {
                int pct = (int)(val + 0.5f);
                if (pct >= 0 && pct <= 100) return pct;
            }
            p = afterNum;
            continue;
        }
        p++;
    }
    return -1;
}

// Livello ancorato: ULTIMA occorrenza di "is now" seguita da una % entro 40 char.
// "Ultima" per robustezza se il body contiene più notifiche concatenate.
static int _scanAnchoredPct(const char* text) {
    if (!text || !*text) return -1;
    int result = -1;
    const char* p = text;
    while ((p = _stristr(p, "is now")) != nullptr) {
        p += 6;
        int pct = _scanFirstPctWithin(p, 40);
        if (pct != -1) result = pct;
    }
    return result;
}

static int _scanLastPct(const char* text) {
    if (!text || !*text) return -1;
    int result = -1;
    const char* p = text;
    while (*p) {
        if (*p >= '0' && *p <= '9') {
            float val = 0;
            while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; }
            if (*p == '.') {
                p++;
                float frac = 0, div = 10;
                while (*p >= '0' && *p <= '9') {
                    frac += (*p - '0') / div;
                    div *= 10;
                    p++;
                }
                val += frac;
            }
            const char* afterNum = p;
            while (*p == ' ') p++;
            if (*p == '%') {
                int pct = (int)(val + 0.5f);
                if (pct >= 0 && pct <= 100) result = pct;
                p++;
                continue;
            }
            p = afterNum;
            continue;
        }
        p++;
    }
    return result;
}

int extractPercentage(const char* subject, const char* body) {
    // 1. Ancora "is now NN%" — il livello attuale nel formato Gasbot reale.
    //    Prima il body (dove Gasbot lo mette), poi il subject.
    int pct = (body && *body) ? _scanAnchoredPct(body) : -1;
    if (pct != -1) return pct;
    pct = (subject && *subject) ? _scanAnchoredPct(subject) : -1;
    if (pct != -1) return pct;

    // 2. Fallback formato sconosciuto: ultima % (subject, poi body).
    pct = (subject && *subject) ? _scanLastPct(subject) : -1;
    if (pct != -1) return pct;
    return (body && *body) ? _scanLastPct(body) : -1;
}

// ---------------------------------------------------------------------------
// Logica controllo pompa (rispetta stato MANUAL)
// ---------------------------------------------------------------------------

static void _applyAgbotLevel(int pct) {
    SystemState st = getSystemState();

    recordAgbotEvent(ntpGetTimestamp().c_str());
    _lastValue  = pct;
    _lastEventMs = millis();

    if (st == STATE_MANUAL) {
        char msg[64];
        snprintf(msg, sizeof(msg), "AgBot: %d%% (MANUAL - pump unchanged)", pct);
        addLogEntry(msg);
        return;
    }

    // In STATE_STALE_DATA recordAgbotEvent() transisce a AUTO, poi si applica la logica.

#if PUMP_MODE == PUMP_MODE_FILL
    bool shouldBeOn  = (pct <= _lowPct);
    bool shouldBeOff = (pct >= _highPct);
#else  // PUMP_MODE_DRAIN
    bool shouldBeOn  = (pct >= _highPct);
    bool shouldBeOff = (pct <= _lowPct);
#endif

    char msg[80];
    if (shouldBeOn) {
        if (!isPumpAllowed()) {
            setPumpAllowed(true);
            _agbotPumpOnMs = millis();
            snprintf(msg, sizeof(msg), "AgBot: %d%% -> PUMP ON", pct);
            addLogEntry(msg);
            Serial.printf("[AgBot] %d%% → PUMP ON\n", pct);
        } else {
            snprintf(msg, sizeof(msg), "AgBot: %d%% (pump already ON)", pct);
            addLogEntry(msg);
        }
    } else if (shouldBeOff) {
        if (isPumpAllowed()) {
            setPumpAllowed(false);
            _agbotPumpOnMs = 0;
            snprintf(msg, sizeof(msg), "AgBot: %d%% -> PUMP OFF", pct);
            addLogEntry(msg);
            Serial.printf("[AgBot] %d%% → PUMP OFF\n", pct);
        } else {
            snprintf(msg, sizeof(msg), "AgBot: %d%% (pump already OFF)", pct);
            addLogEntry(msg);
        }
    } else {
        snprintf(msg, sizeof(msg), "AgBot: %d%% (band %d%%-%d%%, no change)",
                 pct, _lowPct, _highPct);
        addLogEntry(msg);
        Serial.printf("[AgBot] %d%% → no change (between thresholds)\n", pct);
    }
}

// ---------------------------------------------------------------------------
// IMAP callback (passato a imapFetchRecentWithBody)
// ---------------------------------------------------------------------------

static void _onAgbotEmail(int uid, const String& subject, const String& body) {
    Serial.printf("[AgBot] Email UID=%d sub='%s'\n", uid, subject.c_str());
    ledFlashEmail();   // feedback visivo: email ricevuta

    // Copia mutabile del body per la decodifica quoted-printable in-place
    // (Gmail/Gasbot inviano text/plain QP: un soft break "=\r\n" può spezzare
    // il numero del livello a metà riga).
    static char bodyBuf[2048];
    strncpy(bodyBuf, body.c_str(), sizeof(bodyBuf) - 1);
    bodyBuf[sizeof(bodyBuf) - 1] = '\0';
    _decodeQuotedPrintable(bodyBuf);

    int pct = extractPercentage(subject.c_str(), bodyBuf);

    if (pct == -1) {
        setAgbotParseError(true);
        addLogEntry("AgBot: unrecognized email format");
        Serial.println("[AgBot] parse error: no percentage found");
        beepSingle();
        sendStatusEmail("AgBot: unrecognized email format");
        return;
    }

    setAgbotParseError(false);
    _applyAgbotLevel(pct);
}

// ---------------------------------------------------------------------------
// agbotParserInit
// ---------------------------------------------------------------------------

void agbotParserInit() {
    _loadPrefs();
    Serial.printf("[AgBot] Soglie: LOW=%d%% HIGH=%d%% MAX=%dh — mittente '%s'\n",
                  _lowPct, _highPct, _maxHours, _agbotSender.c_str());

    if (_agbotSender.indexOf("example.com") >= 0) {
        Serial.println("[AgBot] WARNING: AgBot sender is still placeholder — update settings");
        setAgbotParseError(true);
    }
}

// ---------------------------------------------------------------------------
// agbotEmailCheck — chiamata dal loop()
// ---------------------------------------------------------------------------

void agbotEmailCheck() {
    // PUMP_ON_MAX safety check prima dell'IMAP:
    // se la pompa è ON per causa AgBot da più di _maxHours ore → spegnimento automatico
    if (_agbotPumpOnMs != 0 && isPumpAllowed() && getSystemState() != STATE_MANUAL) {
        unsigned long elapsed = millis() - _agbotPumpOnMs;
        if (elapsed > (unsigned long)_maxHours * 3600000UL) {
            setPumpAllowed(false);
            _agbotPumpOnMs = 0;
            char msg[64];
            snprintf(msg, sizeof(msg), "AgBot: PUMP_ON_MAX %dh expired - PUMP OFF", _maxHours);
            addLogEntry(msg);
            Serial.printf("[AgBot] Pump ON timeout (%dh) — auto shutoff\n", _maxHours);
            sendStatusEmail("AgBot: pump ON timeout, auto shutoff");
        }
    }

    imapFetchRecentWithBody(_onAgbotEmail, _agbotSender.c_str());
}

// ---------------------------------------------------------------------------
// Getters
// ---------------------------------------------------------------------------

int           agbotGetLastValue()    { return _lastValue; }
unsigned long agbotGetLastEventMs()  { return _lastEventMs; }
bool          agbotIsDataFresh()     { return getSecondsSinceAgbot() < (STALE_DATA_TIMEOUT_MS / 1000UL); }
int           agbotGetLowPct()       { return _lowPct; }
int           agbotGetHighPct()      { return _highPct; }
int           agbotGetMaxHours()     { return _maxHours; }

// ---------------------------------------------------------------------------
// agbotSetThresholds — validazione + salvataggio NVS
// ---------------------------------------------------------------------------

bool agbotSetThresholds(int low, int high, int maxHours) {
    if (low < 1 || low > 99 || high < 1 || high > 99 || low >= high ||
        maxHours < 1 || maxHours > 72) return false;

    _lowPct   = low;
    _highPct  = high;
    _maxHours = maxHours;

    _prefs.begin("agbot", false);
    _prefs.putInt("low_pct",    _lowPct);
    _prefs.putInt("high_pct",   _highPct);
    _prefs.putInt("pump_max_h", _maxHours);
    _prefs.end();
    return true;
}

// ---------------------------------------------------------------------------
// Debug injection (solo con DEBUG_AGBOT definito in config.h)
// ---------------------------------------------------------------------------

#ifdef DEBUG_AGBOT
void agbotTestInject(const String& arg) {
    if (arg == "bad") {
        // Simula email AgBot con testo non riconoscibile (nessuna %)
        _onAgbotEmail(0, String("AgBot Report"), String("Water system operational"));
    } else if (arg == "real") {
        // Replica esatta dell'email Gasbot reale (2026-07-06) — atteso: 88%
        _onAgbotEmail(0, String("Agbot Notification"),
            String("Hi,\r\n\r\nAgbot Liquid Monitor: Maitland C Shed fill level "
                   "has crossed 87% threshold and is now 88%\r\n\r\nAgbot Team\r\n"));
    } else {
        int pct = arg.toInt();
        char sub[32];
        snprintf(sub, sizeof(sub), "Tank level: %d%%", pct);
        _onAgbotEmail(0, String(sub), String(""));
    }
}
#endif
