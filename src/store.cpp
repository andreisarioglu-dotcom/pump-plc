#include "store.h"
#include "config.h"
#include <Preferences.h>

static Settings _s;
static String _mail, _mailPass, _webPass, _zUrl, _zAnon, _zToken;

static String getStr(const char* ns, const char* key, const char* def = "") {
    Preferences p; p.begin(ns, true); String v = p.getString(key, def); p.end(); return v;
}

void storeInit() {
    Preferences p;
    p.begin("agbot", true);                       // 1.x keys
    _s.low  = p.getInt("low_pct", 60);
    _s.high = p.getInt("high_pct", 71);
    _s.maxH = p.getInt("pump_max_h", 4);
    p.end();
    p.begin("email", true);                       // 1.x keys
    _s.notify    = p.getString("cmd_from", EMAIL_OWNER);
    _s.levelFrom = p.getString("agbot_from", AGBOT_SENDER_DOMAIN);
    p.end();
    p.begin("plc2", true);
#ifdef PUMP_MODE
    _s.drain    = p.getBool("drain", PUMP_MODE == PUMP_MODE_DRAIN);
#else
    _s.drain    = p.getBool("drain", false);
#endif
    _s.manualH  = p.getInt("manual_h", 6);
    _s.emailCmd = p.getBool("email_cmd", true);
    _s.senders  = p.getString("senders", "");
    _s.otaAuto  = p.getBool("ota_auto", true);
    _s.rev      = p.getInt("rev", 0);
    p.end();
    if (!cfgValid(_s)) { Settings d; d.notify = _s.notify; _s = d; }

    // logins: NVS first; a private build seeds NVS from config.h once, so later public builds find them
    _mail     = getStr("cred", "mail");
    _mailPass = getStr("cred", "mpass");
    _webPass  = getStr("cred", "wpass");
    if (_mail.length() == 0 && strlen(EMAIL_ADDRESS) > 3 && strlen(EMAIL_APP_PASSWORD) > 3) credSetEmail(EMAIL_ADDRESS, EMAIL_APP_PASSWORD);
    if (_webPass.length() == 0) {
        _webPass = WEB_PASSWORD;
        if (strcmp(WEB_PASSWORD, "changeme") != 0) credSetWebPass(WEB_PASSWORD);
    }
    _zUrl = getStr("zeus", "url"); _zAnon = getStr("zeus", "anon"); _zToken = getStr("zeus", "token");
    if (_zToken.length() == 0 && strlen(ZEUS_LINK_CODE) > 20) zeusSetLink(ZEUS_LINK_CODE);

    Serial.printf("[Store] %s low=%d high=%d max=%dh manual=%dh rev=%d · mailbox %s · Zeus %s\n",
                  _s.drain ? "drain" : "fill", _s.low, _s.high, _s.maxH, _s.manualH, _s.rev,
                  _mail.length() ? "set" : "NOT SET", _zToken.length() ? "linked" : "not linked");
}

const Settings& cfg() { return _s; }

bool cfgValid(const Settings& s, String* why) {
    auto no = [&](const char* m) { if (why) *why = m; return false; };
    if (s.low < 1 || s.low > 99 || s.high < 1 || s.high > 99 || s.low >= s.high) return no("levels: 1-99 and low under high");
    if (s.maxH < 1 || s.maxH > 72) return no("max run: 1-72 hours");
    if (s.manualH < 1 || s.manualH > 72) return no("manual time: 1-72 hours");
    if (s.notify.length() > 80 || (s.notify.length() && (s.notify.indexOf('@') < 1 || s.notify.indexOf(' ') >= 0 || s.notify.indexOf('"') >= 0)))
        return no("notification email is not an address");
    if (s.senders.length() > 300 || s.senders.indexOf('"') >= 0) return no("allowed senders too long");
    if (s.levelFrom.length() < 3 || s.levelFrom.length() > 64 || s.levelFrom.indexOf('"') >= 0 || s.levelFrom.indexOf('\\') >= 0)
        return no("level sender: 3-64 characters");
    return true;
}

bool cfgSave(const Settings& s, String* why) {
    if (!cfgValid(s, why)) return false;
    _s = s;
    Preferences p;
    p.begin("agbot", false); p.putInt("low_pct", s.low); p.putInt("high_pct", s.high); p.putInt("pump_max_h", s.maxH); p.end();
    p.begin("email", false); p.putString("cmd_from", s.notify); p.putString("agbot_from", s.levelFrom); p.end();
    p.begin("plc2", false);
    p.putBool("drain", s.drain); p.putInt("manual_h", s.manualH); p.putBool("email_cmd", s.emailCmd);
    p.putString("senders", s.senders); p.putBool("ota_auto", s.otaAuto); p.putInt("rev", s.rev);
    p.end();
    return true;
}

String credEmail()     { return _mail; }
String credEmailPass() { return _mailPass; }
bool credSetEmail(const String& addrIn, const String& pass) {
    String addr = addrIn; addr.trim();
    if (addr.length() > 80 || (addr.length() && (addr.indexOf('@') < 1 || addr.indexOf(' ') >= 0 || addr.indexOf('"') >= 0))) return false;
    if (pass.length() > 64) return false;
    _mail = addr;
    if (pass.length()) _mailPass = pass;
    if (addr.length() == 0) _mailPass = "";
    Preferences p; p.begin("cred", false); p.putString("mail", _mail); p.putString("mpass", _mailPass); p.end();
    return true;
}
String credWebUser() { return WEB_USERNAME; }
String credWebPass() { return _webPass; }
bool credWebPassIsDefault() { return _webPass == "changeme"; }
bool credSetWebPass(const String& pass) {
    if (pass.length() < 6 || pass.length() > 40 || pass.indexOf('"') >= 0) return false;
    _webPass = pass;
    Preferences p; p.begin("cred", false); p.putString("wpass", _webPass); p.end();
    return true;
}

String zeusUrl()   { return _zUrl; }
String zeusAnon()  { return _zAnon; }
String zeusToken() { return _zToken; }
bool zeusSetLink(const String& codeIn) {
    String code = codeIn; code.trim();
    String url, anon, token;
    if (code.length()) {
        int a = code.indexOf('#'), b = code.indexOf('#', a + 1);
        if (a < 12 || b < 0) return false;
        url = code.substring(0, a); anon = code.substring(a + 1, b); token = code.substring(b + 1);
        url.trim(); anon.trim(); token.trim();
        while (url.endsWith("/")) url.remove(url.length() - 1);
        if (!url.startsWith("https://") || url.length() > 120 || anon.length() < 20 || anon.length() > 400 ||
            token.length() < 16 || token.length() > 100 || token.indexOf('"') >= 0 || anon.indexOf('"') >= 0) return false;
    }
    _zUrl = url; _zAnon = anon; _zToken = token;
    Preferences p; p.begin("zeus", false); p.putString("url", url); p.putString("anon", anon); p.putString("token", token); p.end();
    return true;
}
