#include "manual_command_email.h"
#include "imap_raw.h"
#include "agbot_email_parser.h"
#include "system_health.h"
#include "pump_controller.h"
#include "alarm_io.h"
#include "ntp_time.h"
#include "config.h"
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <Preferences.h>

// ---------------------------------------------------------------------------
// Comandi via email (subject case-insensitive):
//   "on"     → 1 beep + relè CH1 ON  (MANUAL)
//   "off"    → 2 beep + relè CH1 OFF (MANUAL)
//   "auto"   → torna AUTO
//   "status" → stato su Serial
// Accettati solo dal mittente configurato (filtro FROM nel UID SEARCH).
// ---------------------------------------------------------------------------

static Preferences _emailPrefs;
static String      _cmdSender;   // mittente autorizzato (NVS, default EMAIL_OWNER)

void manualCommandEmailInit() {
    _emailPrefs.begin("email", true);
    _cmdSender = _emailPrefs.getString("cmd_from", "");
    _emailPrefs.end();
    if (_cmdSender.length() == 0) _cmdSender = EMAIL_OWNER;
    Serial.printf("[Email] Mittente comandi autorizzato: '%s'\n", _cmdSender.c_str());
}

String manualCmdGetSender() { return _cmdSender; }

bool manualCmdSetSender(const String& sender) {
    String s = sender;
    s.trim();
    // Minimo sensato: contiene "@" o "." ed è corto abbastanza per il SEARCH
    if (s.length() < 3 || s.length() > 64 ||
        (s.indexOf('@') < 0 && s.indexOf('.') < 0) ||
        s.indexOf('"') >= 0) return false;
    _cmdSender = s;
    _emailPrefs.begin("email", false);
    _emailPrefs.putString("cmd_from", _cmdSender);
    _emailPrefs.end();
    Serial.printf("[Email] Nuovo mittente comandi: '%s'\n", _cmdSender.c_str());
    return true;
}

static void _onEmail(int uid, const String& rawSubject) {
    String sub = rawSubject;
    sub.toLowerCase();
    sub.trim();

    Serial.println("[Email] Subject: '" + sub + "' (UID " + String(uid) + ")");
    ledFlashEmail();   // feedback visivo: email ricevuta

    if (sub == "on") {
        enterManualMode();
        setPumpAllowed(true);
        beepSingle();
        addLogEntry(("Email: PUMP ON — " + ntpGetTimestamp()).c_str());
        Serial.println("[Email] → PUMP ON");

    } else if (sub == "off") {
        enterManualMode();
        setPumpAllowed(false);
        beepSingle(); delay(220); beepSingle();
        addLogEntry(("Email: PUMP OFF — " + ntpGetTimestamp()).c_str());
        Serial.println("[Email] → PUMP OFF");

    } else if (sub == "auto") {
        setSystemState(STATE_AUTO);
        addLogEntry(("Email: back to AUTO — " + ntpGetTimestamp()).c_str());
        Serial.println("[Email] → AUTO");

    } else if (sub == "status") {
        Serial.printf("[Email] STATUS — pompa:%s modo:%s uptime:%lus\n",
            isPumpAllowed() ? "ON" : "OFF",
            systemStateToString(getSystemState()),
            millis() / 1000);

    } else {
        Serial.println("[Email] Subject ignorato: '" + sub + "'");
        addLogEntry(("Email ignored (subject: " + sub + ")").c_str());
    }
}

// ---------------------------------------------------------------------------

void manualCommandEmailCheck() {
    if (WiFi.status() != WL_CONNECTED) return;

    // Filtro FROM: solo il mittente autorizzato. NOT FROM mittente AgBot:
    // il check comandi non deve MAI processare/cancellare le email livello,
    // nemmeno quando i due mittenti si sovrappongono (test con sample
    // inviati dal proprio account).
    int result = imapFetchRecent(_onEmail, _cmdSender.c_str(),
                                 agbotGetSenderDomain().c_str());
    if (result < 0)
        Serial.println("[Email] Errore connessione IMAP");
    else if (result == 0)
        Serial.println("[Email] Nessun messaggio nuovo");
    else
        Serial.printf("[Email] Processate %d email\n", result);
}

// ---------------------------------------------------------------------------
// deleteOldEmails — cancella email più vecchie di 30 giorni
// ---------------------------------------------------------------------------

void deleteOldEmails() {
    if (!ntpIsSynced()) {
        Serial.println("[Email] deleteOldEmails: NTP non sync, skip");
        return;
    }
    if (WiFi.status() != WL_CONNECTED) return;

    time_t cutoff = time(nullptr) - (30L * 24 * 3600);
    struct tm t;
    gmtime_r(&cutoff, &t);
    static const char* months[] = {
        "Jan","Feb","Mar","Apr","May","Jun",
        "Jul","Aug","Sep","Oct","Nov","Dec"
    };
    char before[16];
    snprintf(before, sizeof(before), "%02d-%s-%04d",
             t.tm_mday, months[t.tm_mon], 1900 + t.tm_year);

    Serial.println("[Email] Elimino email prima del " + String(before));

    int result = imapDeleteBefore(before);
    if (result < 0)
        Serial.println("[Email] deleteOldEmails: errore connessione");
    else
        Serial.printf("[Email] Eliminate %d email vecchie\n", result);
}

// ---------------------------------------------------------------------------

void sendStatusEmail(const char* context) {
    Serial.printf("[Email] sendStatusEmail('%s') — TODO Task 8\n", context);
}
