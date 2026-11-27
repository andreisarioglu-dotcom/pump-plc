#include "control.h"
#include "pump_controller.h"
#include "system_health.h"
#include "events.h"
#include "store.h"
#include "mailbox.h"
#include "alarm_io.h"
#include "ntp_time.h"
#include "config.h"
#include <Preferences.h>
#include <WiFi.h>

static uint32_t _onSinceS = 0;
static uint32_t _manualSinceS = 0;
static bool     _timerActive = false;
static uint32_t _timerEndS = 0;
static int      _level = -1;
static uint32_t _levelAgeAtSeenS = 0, _levelSeenS = 0;
static bool     _wasRunning = false;

static const char* srcName(CtlSrc s) {
    switch (s) {
        case SRC_LEVEL: return "level"; case SRC_ZEUS: return "zeus"; case SRC_WEB: return "web";
        case SRC_EMAIL: return "email"; case SRC_TIMER: return "timer"; case SRC_SAFETY: return "safety";
        case SRC_SERIAL: return "serial"; default: return "update";
    }
}

static void rememberRunning(bool on) {
    Preferences p; p.begin("plc2", false); p.putBool("running", on); p.end();
}

void ctlInit() {
    Preferences p; p.begin("plc2", false);
    _wasRunning = p.getBool("running", false);
    if (_wasRunning) p.putBool("running", false);
    p.end();
}

// Switches the relay and, when the state really changed, records it and tells the notification address.
static bool switchPump(bool on, CtlSrc src, const String& detail, const String& who) {
    bool was = isPumpAllowed();
    setPumpAllowed(on);
    if (was == on) return false;
    if (on) _onSinceS = uptimeS();
    rememberRunning(on);
    evAdd(on ? "pump_on" : "pump_off", srcName(src), detail, on ? 1 : 0, _level);
    // the person who sent an email command gets the reply itself; everyone else's change is announced
    const String& to = cfg().notify;
    if (to.length() && !(src == SRC_EMAIL && who.equalsIgnoreCase(to))) {
        String body = String("The pump switched ") + (on ? "ON" : "OFF") + ".\nWhy: " + detail +
                      (who.length() ? "\nBy: " + who : "") + "\n\n" + ctlStatusText();
        mailQueue(to, String("PUMP-PLC: pump ") + (on ? "ON" : "OFF"), body);
    }
    return true;
}

static void enterManual() { setSystemState(STATE_MANUAL); _manualSinceS = uptimeS(); }

String ctlOn(CtlSrc src, long minutes, const String& who) {
    long maxMin = (long)cfg().maxH * 60;
    String note;
    if (minutes > maxMin) { minutes = maxMin; note = " (limited to the " + String(cfg().maxH) + " h run limit)"; }
    enterManual();
    String detail = minutes > 0 ? "on for " + String(minutes) + " min" : "switched on";
    bool changed = switchPump(true, src, detail + " by " + srcName(src), who);
    if (!changed) _onSinceS = uptimeS();          // a new ON order restarts the run limit
    if (minutes > 0) { _timerActive = true; _timerEndS = uptimeS() + (uint32_t)minutes * 60; }
    else _timerActive = false;
    if (!changed) evAdd("command", srcName(src), "on" + (minutes > 0 ? " for " + String(minutes) + " min" : String("")) + ": pump was already on");
    beepSingle();
    return minutes > 0 ? "Pump ON for " + String(minutes) + " minutes, then OFF by itself" + note + "."
                       : "Pump ON (manual). It stops by itself when a level email says the tank reached the stop level, or after " + String(cfg().maxH) + " h at the latest.";
}

String ctlOff(CtlSrc src, long delayMinutes, const String& who) {
    enterManual();
    if (delayMinutes > 0) {
        _timerActive = true; _timerEndS = uptimeS() + (uint32_t)delayMinutes * 60;
        evAdd("command", srcName(src), "off in " + String(delayMinutes) + " min");
        return "Pump will switch OFF in " + String(delayMinutes) + " minutes (" + (isPumpAllowed() ? "it is ON now" : "it is already OFF") + ").";
    }
    _timerActive = false;
    bool changed = switchPump(false, src, String("switched off by ") + srcName(src), who);
    if (!changed) evAdd("command", srcName(src), "off: pump was already off");
    beepSingle();
    return "Pump OFF (manual).";
}

String ctlAuto(CtlSrc src, const String& who) {
    (void)who;
    _timerActive = false;
    bool was = getSystemState() == STATE_MANUAL;
    setSystemState(STATE_AUTO);
    if (was) evAdd("mode", srcName(src), "back to automatic");
    return String("Automatic mode: the pump follows the tank level emails. Pump is ") + (isPumpAllowed() ? "ON" : "OFF") + " now.";
}

void ctlLevel(int pct, uint32_t ageS, bool ageKnown, const char* what) {
    _level = pct; _levelAgeAtSeenS = ageKnown ? ageS : 0; _levelSeenS = uptimeS();
    const Settings& s = cfg();
    bool wantOn  = s.drain ? pct >= s.high : pct <= s.low;
    bool wantOff = s.drain ? pct <= s.low  : pct >= s.high;
    String age = ageKnown ? (ageS < 5400 ? String(ageS / 60) + " min old" : String(ageS / 3600) + " h old") : String("age unknown");
    String src = what;   // "(email 2 min old)" / "(Agbot webhook 0 min old)"

    if (ageKnown && ageS > LEVEL_FRESH_S) {
        // the tank may look very different by now: record it, never start or stop a pump on old news
        evAdd("level", "level", src + " " + age + ": too old, pump not changed", -1, pct);
        return;
    }
    if (getSystemState() == STATE_MANUAL) {
        // 2.0.2: a pump a person switched on still stops when the tank reaches the stop level (overflow, or a dry
        // tank when draining). Manual mode never STARTS a pump on a level email. Then automatic again.
        if (wantOff && isPumpAllowed()) {
            String edge = s.drain ? "at or under " + String(s.low) : "at or over " + String(s.high);
            evAdd("level", "level", String(pct) + "% is " + edge + "% (" + src + " " + age + "): stop level reached, pump was on by hand", -1, pct);
            _timerActive = false;
            switchPump(false, SRC_LEVEL, "tank at " + String(pct) + "%: stop level reached (the pump was on by hand)", "");
            setSystemState(STATE_AUTO);
            evAdd("mode", "level", "back to automatic");
            return;
        }
        evAdd("level", "level", "manual mode: pump not changed", -1, pct);
        return;
    }
    if (wantOn) {
        evAdd("level", "level", String(pct) + "% is " + (s.drain ? "at or over " + String(s.high) : "at or under " + String(s.low)) + "% (" + src + " " + age + ")", -1, pct);
        if (!switchPump(true, SRC_LEVEL, "tank at " + String(pct) + "%", "")) { /* already on: the run limit keeps counting from the first start */ }
        _timerActive = false;
    } else if (wantOff) {
        evAdd("level", "level", String(pct) + "% is " + (s.drain ? "at or under " + String(s.low) : "at or over " + String(s.high)) + "% (" + src + " " + age + ")", -1, pct);
        switchPump(false, SRC_LEVEL, "tank at " + String(pct) + "%", "");
        _timerActive = false;
    } else {
        evAdd("level", "level", "between " + String(s.low) + "% and " + String(s.high) + "%: pump not changed", -1, pct);
    }
}

void ctlProcess() {
    uint32_t now = uptimeS();
    if (_timerActive && (int32_t)(now - _timerEndS) >= 0) {
        _timerActive = false;
        switchPump(false, SRC_TIMER, "timer finished", "");
    }
    if (isPumpAllowed() && now - _onSinceS > (uint32_t)cfg().maxH * 3600UL) {
        _timerActive = false;
        switchPump(false, SRC_SAFETY, "ran " + String(cfg().maxH) + " h, the run limit: stopped. No level email said the tank reached the stop level", "");
        beepSingle();
    }
    if (getSystemState() == STATE_MANUAL && !_timerActive && now - _manualSinceS > (uint32_t)cfg().manualH * 3600UL) {
        setSystemState(STATE_AUTO);
        evAdd("mode", "timer", "manual for " + String(cfg().manualH) + " h: back to automatic");
    }
}

int      ctlLevelPct()  { return _level; }
uint32_t ctlLevelAgeS() { return _level < 0 ? UINT32_MAX : _levelAgeAtSeenS + (uptimeS() - _levelSeenS); }
uint32_t ctlRunS()      { return isPumpAllowed() ? uptimeS() - _onSinceS : 0; }
long     ctlTimerLeftS(){ return _timerActive ? (long)(int32_t)(_timerEndS - uptimeS()) : -1; }
bool     ctlWasRunningAtRestart() { return _wasRunning; }

String ctlStatusText() {
    const Settings& s = cfg();
    String b;
    b.reserve(360);
    b += String("Pump: ") + (isPumpAllowed() ? "ON" : "OFF");
    if (isPumpAllowed()) b += " for " + String(ctlRunS() / 60) + " min";
    b += String("\nMode: ") + (getSystemState() == STATE_MANUAL ? "MANUAL" : "AUTO") + "\n";
    if (_level < 0) b += "Tank level: no level email since the last restart\n";
    else { uint32_t a = ctlLevelAgeS(); b += "Tank level: " + String(_level) + "% (" + (a < 5400 ? String(a / 60) + " min" : String(a / 3600) + " h") + " ago)\n"; }
    b += String(s.drain ? "Drain" : "Fill") + ": ON at " + String(s.drain ? s.high : s.low) + "%, OFF at " + String(s.drain ? s.low : s.high) + "%, run limit " + String(s.maxH) + " h\n";
    if (_timerActive) b += "Timer: pump OFF in " + String(ctlTimerLeftS() / 60 + 1) + " min\n";
    b += "Page: http://" + WiFi.localIP().toString() + "\n";
    b += "Firmware: " FW_VERSION "   Time: " + ntpGetTimestamp() + "\n";
    return b;
}
