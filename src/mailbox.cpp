#include "mailbox.h"
#include "smtp_raw.h"
#include "text_parse.h"
#include "control.h"
#include "events.h"
#include "store.h"
#include "system_health.h"
#include "alarm_io.h"
#include "ntp_time.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>
#include <time.h>

#define IMAP_LINE_TIMEOUT_MS   8000
#define IMAP_TOTAL_TIMEOUT_MS 22000     // whole session; the loop watchdog is 30 s
#define MAX_LINE   600
#define MAX_UIDS   24
#define MAX_LEVELS_PER_SESSION   6
#define MAX_COMMANDS_PER_SESSION 5

// ---------------------------------------------------------------------------------------------
// outbox
// ---------------------------------------------------------------------------------------------
#define OUTBOX_SLOTS 6
struct OutMail { bool used = false; uint8_t tries = 0; String to, subject, body; };
static OutMail  _out[OUTBOX_SLOTS];
static uint32_t _lastSmtpMs = 0;

void mailQueue(const String& to, const String& subject, const String& body) {
    if (to.length() < 5 || !mailConfigured()) return;
    for (auto& m : _out) if (!m.used) { m.used = true; m.tries = 0; m.to = to; m.subject = subject; m.body = body; return; }
    addLogEntry("Outbox full: an email was dropped");
}

// ---------------------------------------------------------------------------------------------
// state
// ---------------------------------------------------------------------------------------------
static long     _lastCmdUid = -1;       // highest inbox UID already looked at for commands (-1 = first session)
static uint32_t _lastPollMs = 0;
static bool     _pollNow = true;
static String   _status = "not checked yet";
static uint32_t _lastOkS = 0;
static bool     _everOk = false;
static uint8_t  _failStreak = 0;

void mailInit() {}
void mailPollNow() { _pollNow = true; }
bool mailConfigured() { return credEmail().length() > 4 && credEmailPass().length() > 3; }
String mailStatus() {
    if (!mailConfigured()) return "not set up";
    if (_everOk && _status == "ok") return "ok " + String(uptimeS() - _lastOkS) + " s ago";
    return _status;
}
uint32_t mailLastOkAgeS() { return _everOk ? uptimeS() - _lastOkS : UINT32_MAX; }

// ---------------------------------------------------------------------------------------------
// IMAP session
// ---------------------------------------------------------------------------------------------
struct Imap {
    WiFiClientSecure c;
    uint32_t t0 = 0;
    int tag = 0;
    char line[MAX_LINE];
    long uidNext = -1;

    bool timeUp() { return millis() - t0 > IMAP_TOTAL_TIMEOUT_MS; }

    bool readLine() {
        int i = 0; uint32_t t = millis();
        while (millis() - t < IMAP_LINE_TIMEOUT_MS && !timeUp()) {
            if (c.available()) {
                char ch = c.read();
                if (ch == '\r') continue;
                if (ch == '\n') { line[i] = 0; return true; }
                if (i < MAX_LINE - 1) line[i++] = ch;
            } else if (!c.connected()) break;
            else delay(1);
        }
        line[i] = 0; return false;
    }
    // Sends a command; reads to its tagged answer. onLine sees every untagged line. true = OK.
    template <typename F> bool cmd(const String& text, F onLine) {
        char tg[8]; snprintf(tg, sizeof(tg), "A%03d", ++tag);
        c.print(tg); c.print(' '); c.print(text); c.print("\r\n");
        size_t tl = strlen(tg);
        for (int i = 0; i < 200; i++) {
            if (!readLine()) return false;
            if (strncmp(line, tg, tl) == 0 && line[tl] == ' ') return strncmp(line + tl + 1, "OK", 2) == 0;
            onLine(line);
        }
        return false;
    }
    bool cmd(const String& text) { return cmd(text, [](const char*) {}); }

    static String quoted(const String& s) {
        String r = "\"";
        for (size_t i = 0; i < s.length(); i++) { char ch = s[i]; if (ch == '"' || ch == '\\') r += '\\'; r += ch; }
        return r + "\"";
    }

    // "" when signed in and INBOX is open, otherwise what went wrong
    String open() {
        t0 = millis();
        c.setInsecure();
        c.setTimeout(10);
        c.setHandshakeTimeout(12);
        if (!c.connect(EMAIL_IMAP_HOST, EMAIL_IMAP_PORT)) return "cannot reach the mail server";
        if (!readLine() || strncmp(line, "* OK", 4) != 0) return "mail server did not greet";
        if (!cmd("LOGIN " + quoted(credEmail()) + " " + quoted(credEmailPass()))) return timeUp() ? "mail server too slow" : "login refused (app password?)";
        bool ok = cmd(String("SELECT INBOX"), [this](const char* l) {
            const char* p = strstr(l, "[UIDNEXT ");
            if (p) uidNext = atol(p + 9);
        });
        return ok ? "" : "cannot open the inbox";
    }
    int search(const String& criteria, long* uids, int max) {
        int n = 0;
        bool ok = cmd("UID SEARCH " + criteria, [&](const char* l) {
            if (strncmp(l, "* SEARCH", 8) != 0) return;
            const char* p = l + 8;
            while (*p) {
                while (*p == ' ') p++;
                if (!isdigit((unsigned char)*p)) break;
                long u = atol(p);
                if (u > 0 && n < max) uids[n++] = u;
                while (isdigit((unsigned char)*p)) p++;
            }
        });
        return ok ? n : -1;
    }
    // UID FETCH <uid> (INTERNALDATE <item>): the literal of <item> into out, the arrival time into *when.
    bool fetch(long uid, const char* item, char* out, int outSize, time_t* when, bool* gotWhen) {
        out[0] = 0; if (gotWhen) *gotWhen = false;
        bool got = false;
        char tg[8]; snprintf(tg, sizeof(tg), "A%03d", ++tag);
        c.printf("%s UID FETCH %ld (INTERNALDATE %s)\r\n", tg, uid, item);
        size_t tl = strlen(tg);
        for (int i = 0; i < 60; i++) {
            if (!readLine()) return false;
            if (strncmp(line, tg, tl) == 0 && line[tl] == ' ') return got && strncmp(line + tl + 1, "OK", 2) == 0;
            if (when && gotWhen && !*gotWhen) { time_t t; if (tpInternalDate(line, &t)) { *when = t; *gotWhen = true; } }
            size_t len = strlen(line);
            const char* lb = strrchr(line, '{');
            if (!got && lb && len > 2 && line[len - 1] == '}') {
                long n = atol(lb + 1); int pos = 0; uint32_t t = millis();
                while (n > 0 && millis() - t < IMAP_LINE_TIMEOUT_MS && !timeUp()) {
                    if (c.available()) { char ch = c.read(); if (pos < outSize - 1) out[pos++] = ch; n--; }
                    else if (!c.connected()) break;
                    else delay(1);
                }
                out[pos] = 0;
                if (n > 0) return false;
                got = true;
            }
        }
        return false;
    }
    bool archive(long uid) { return cmd("UID STORE " + String(uid) + " +FLAGS (\\Seen \\Deleted)"); }
    void close(bool expunge) { if (expunge) cmd("EXPUNGE"); cmd("LOGOUT"); c.stop(); }
};

static String sinceYesterday() {
    time_t t = time(nullptr) - 86400; struct tm tm; gmtime_r(&t, &tm);
    static const char* mon[] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };
    char b[24]; snprintf(b, sizeof(b), "SINCE %02d-%s-%04d", tm.tm_mday, mon[tm.tm_mon], 1900 + tm.tm_year);
    return String(b);
}

static char _hdr[700];
static char _body[2048];

static const char* HELP =
    "Commands (the email subject):\n"
    "  on / start         pump ON\n"
    "  on 30              pump ON for 30 minutes\n"
    "  off / stop         pump OFF\n"
    "  off 30             pump OFF in 30 minutes\n"
    "  auto               back to automatic (follows the tank level)\n"
    "  status             this status\n";

// One command email from an allowed sender: run it (or say why not) and answer by email.
static void runCommand(const String& from, const String& subject, bool ageKnown, uint32_t ageS) {
    TpCommand pc = tpParseCommand(subject.c_str());
    String clean = pc.clean.c_str();
    ledFlashEmail();
    if (pc.cmd == TP_NONE) {
        evAdd("email", "email", "from " + from + ": \"" + subject.substring(0, 50) + "\" is not a command");
        mailQueue(from, "PUMP-PLC: command not understood", "Subject \"" + subject + "\" is not a command.\n\n" + HELP + "\n" + ctlStatusText());
        return;
    }
    if (pc.cmd == TP_BAD_TIMER) {
        mailQueue(from, "PUMP-PLC: timer not valid", "\"" + subject + "\": minutes must be between 1 and 1440.\n\n" + HELP + "\n" + ctlStatusText());
        return;
    }
    if (pc.cmd == TP_STATUS) { mailQueue(from, "PUMP-PLC: status", ctlStatusText()); return; }
    // an order that sat in the mailbox (controller off, no network) must never run late
    if (!ageKnown || ageS > COMMAND_FRESH_S) {
        String why = ageKnown ? "it was sent " + String(ageS / 60) + " minutes ago" : "its time could not be read";
        evAdd("email", "email", "from " + from + ": \"" + clean + "\" not run, " + why);
        mailQueue(from, "PUMP-PLC: command NOT run (too old)", "\"" + subject + "\" was not run: " + why +
                  " (limit " + String(COMMAND_FRESH_S / 60) + " min). Send it again if you still want it.\n\n" + ctlStatusText());
        return;
    }
    String did;
    if (pc.cmd == TP_ON)        did = ctlOn(SRC_EMAIL, pc.minutes, from);
    else if (pc.cmd == TP_OFF)  did = ctlOff(SRC_EMAIL, pc.minutes, from);
    else                        did = ctlAuto(SRC_EMAIL, from);
    mailQueue(from, "PUMP-PLC: done, " + clean, did + "\n\n" + ctlStatusText());
}

static void pollMailbox() {
    esp_task_wdt_reset();
    Imap im;
    String err = im.open();
    if (err.length()) {
        im.c.stop();
        _status = err;
        if (++_failStreak == 5) evAdd("error", "email", "mailbox: " + err);     // once, after 5 minutes of failures
        return;
    }
    const Settings& s = cfg();
    bool expunge = false;
    time_t now = time(nullptr);
    long uids[MAX_UIDS];

    // 1. levels -------------------------------------------------------------------------------
    int n = im.search(sinceYesterday() + " FROM " + Imap::quoted(s.levelFrom), uids, MAX_UIDS);
    int lastPct = -1; uint32_t lastAge = 0; bool lastAgeKnown = false; int read = 0;
    // newest last; when there are more than we read in one go, keep the newest ones
    for (int i = (n > MAX_LEVELS_PER_SESSION ? n - MAX_LEVELS_PER_SESSION : 0); i < n && !im.timeUp(); i++) {
        esp_task_wdt_reset();
        time_t when = 0; bool gotWhen = false;
        if (!im.fetch(uids[i], "BODY.PEEK[HEADER.FIELDS (SUBJECT)]", _hdr, sizeof(_hdr), &when, &gotWhen)) break;
        String subject = tpDecodeMimeWords(tpHeader(_hdr, "Subject")).c_str();
        if (!im.fetch(uids[i], "BODY.PEEK[TEXT]<0.2040>", _body, sizeof(_body), nullptr, nullptr)) break;
        tpDecodeQuotedPrintable(_body);
        int pct = tpLevelPercent(subject.c_str(), _body);
        ledFlashEmail();
        if (pct < 0) {
            // Gasbot also sends other notices (battery, sensor offline): not a level, nothing to do
            String text = String(_body).substring(0, 90); text.replace("\r", " "); text.replace("\n", " ");
            evAdd("email", "level", "Gasbot email without a level: " + text);
            setAgbotParseError(true);
        } else {
            setAgbotParseError(false);
            if (lastPct >= 0) evAdd("level", "level", "older email, replaced by a newer one", -1, lastPct);
            lastPct = pct; lastAgeKnown = gotWhen; lastAge = (gotWhen && now > when) ? (uint32_t)(now - when) : 0;
        }
        if (im.archive(uids[i])) expunge = true;
        read++;
    }
    if (lastPct >= 0) ctlLevel(lastPct, lastAge, lastAgeKnown);   // only the newest level may switch the pump

    // 2. commands -----------------------------------------------------------------------------
    if (s.emailCmd && !im.timeUp()) {
        String crit = (_lastCmdUid < 0) ? sinceYesterday() : "UID " + String(_lastCmdUid + 1) + ":*";
        n = im.search(crit + " NOT FROM " + Imap::quoted(s.levelFrom), uids, MAX_UIDS);
        String allowed = s.notify + "," + s.senders;
        String me = credEmail(); me.toLowerCase();
        int done = 0; long seen = _lastCmdUid;
        for (int i = 0; i < n && done < MAX_COMMANDS_PER_SESSION && !im.timeUp(); i++) {
            if (uids[i] <= _lastCmdUid) continue;      // "UID n:*" always returns the newest message, even an old one
            esp_task_wdt_reset();
            time_t when = 0; bool gotWhen = false;
            if (!im.fetch(uids[i], "BODY.PEEK[HEADER.FIELDS (SUBJECT FROM)]", _hdr, sizeof(_hdr), &when, &gotWhen)) break;
            seen = uids[i];
            String from = tpAddress(tpHeader(_hdr, "From")).c_str();
            String subject = tpDecodeMimeWords(tpHeader(_hdr, "Subject")).c_str();
            subject.trim();
            String subjectLow = subject; subjectLow.toLowerCase();
            // our own notifications come back into this inbox when the notification address is this mailbox
            if (from == me && subjectLow.indexOf("pump-plc") >= 0) continue;
            if (!tpSenderAllowed(from.c_str(), allowed.c_str())) continue;     // not for us: left untouched
            runCommand(from, subject, gotWhen, (gotWhen && now > when) ? (uint32_t)(now - when) : 0);
            if (im.archive(uids[i])) expunge = true;
            done++;
        }
        if (_lastCmdUid < 0 && n >= 0 && done < MAX_COMMANDS_PER_SESSION && !im.timeUp()) {
            // first session done: from now on only what arrives after this point
            _lastCmdUid = (im.uidNext > 0 ? im.uidNext - 1 : seen < 0 ? 0 : seen);
            if (seen > _lastCmdUid) _lastCmdUid = seen;
        } else if (seen > _lastCmdUid && _lastCmdUid >= 0) _lastCmdUid = seen;
    }

    bool ok = !im.timeUp();
    im.close(expunge);
    if (ok) {
        if (_failStreak >= 5) evAdd("email", "email", "mailbox reachable again");
        _failStreak = 0; _status = "ok"; _lastOkS = uptimeS(); _everOk = true;
    } else _status = "mail server too slow";
    (void)read;
}

bool mailProcess() {
    if (WiFi.status() != WL_CONNECTED || !mailConfigured()) return false;

    // one email out per pass, 10 s apart
    if (millis() - _lastSmtpMs > 10000UL) {
        for (auto& m : _out) {
            if (!m.used) continue;
            _lastSmtpMs = millis();
            esp_task_wdt_reset();
            bool ok = smtpSendMail(m.to.c_str(), m.subject.c_str(), m.body);
            if (ok || ++m.tries >= 3) {
                if (!ok) evAdd("error", "email", "could not send \"" + m.subject.substring(0, 60) + "\"");
                m.used = false; m.to = ""; m.subject = ""; m.body = "";
            }
            return true;
        }
    }
    // the age of an email needs a clock
    if (!ntpIsSynced()) { _status = "waiting for the clock"; return false; }
    if (_pollNow || millis() - _lastPollMs > (uint32_t)EMAIL_POLL_S * 1000UL) {
        _pollNow = false; _lastPollMs = millis();
        pollMailbox();
        _lastSmtpMs = millis() - 7000;     // a reply waits 3 s, not 10
        return true;
    }
    return false;
}
