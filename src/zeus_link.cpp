#include "zeus_link.h"
#include "store.h"
#include "control.h"
#include "events.h"
#include "mailbox.h"
#include "ota_update.h"
#include "pump_controller.h"
#include "system_health.h"
#include "config.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_system.h>
#include <esp_task_wdt.h>

static uint32_t _lastPollMs = 0;
static bool     _soon = true;
static String   _status = "not checked yet";
static uint32_t _lastOkS = 0; static bool _everOk = false;
static String   _bootId;
static uint32_t _rebootAtMs = 0;
static uint32_t _fastUntilMs = 0;   // Zeus asked for full speed until then (fast_s: page open, command queued)
static void fastFor(uint32_t s) { uint32_t until = millis() + s * 1000UL; if ((int32_t)(until - _fastUntilMs) > 0) _fastUntilMs = until; }

bool zeusLinked() { return zeusToken().length() > 0 && zeusUrl().length() > 0; }
void zeusPollSoon() { _soon = true; }
String zeusLinkStatus() {
    if (!zeusLinked()) return "not linked";
    if (_everOk && _status == "ok") return "ok " + String(uptimeS() - _lastOkS) + " s ago";
    return _status;
}

static String esc(const String& s) {
    String r; r.reserve(s.length() + 4);
    for (size_t i = 0; i < s.length(); i++) { char c = s[i]; if (c == '"' || c == '\\') { r += '\\'; r += c; } else if ((unsigned char)c < 0x20) r += ' '; else r += c; }
    return r;
}
static const char* resetReason() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power on"; case ESP_RST_SW: return "restart"; case ESP_RST_PANIC: return "crash";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
        case ESP_RST_BROWNOUT: return "low voltage"; case ESP_RST_EXT: return "reset button";
        default: return "other";
    }
}

String zeusStatusJson() {
    if (_bootId.length() == 0) { char b[12]; snprintf(b, sizeof(b), "%08lx", (unsigned long)esp_random()); _bootId = b; }
    const Settings& s = cfg();
    uint32_t la = ctlLevelAgeS();
    String j = "{";
    j += "\"fw\":\"" FW_VERSION "\"";
    j += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
    j += ",\"boot\":\"" + _bootId + "\"";
    j += String(",\"pump\":") + (isPumpAllowed() ? "true" : "false");
    j += String(",\"mode\":\"") + (getSystemState() == STATE_MANUAL ? "MANUAL" : "AUTO") + "\"";
    j += ",\"level\":" + (ctlLevelPct() < 0 ? String("null") : String(ctlLevelPct()));
    j += ",\"level_age_s\":" + (la == UINT32_MAX ? String("null") : String(la));
    j += ",\"run_s\":" + String(ctlRunS());
    j += ",\"timer_s\":" + (ctlTimerLeftS() < 0 ? String("null") : String(ctlTimerLeftS()));
    j += ",\"rssi\":" + String(WiFi.RSSI());
    j += ",\"ssid\":\"" + esc(WiFi.SSID()) + "\"";
    j += ",\"up_s\":" + String(uptimeS());
    j += ",\"heap\":" + String(ESP.getFreeHeap());
    j += String(",\"reset\":\"") + resetReason() + "\"";
    j += String(",\"was_running\":") + (ctlWasRunningAtRestart() ? "true" : "false");
    j += ",\"rev\":" + String(s.rev);
    j += ",\"mail\":\"" + esc(mailStatus()) + "\"";
    j += ",\"mail_box\":\"" + esc(credEmail()) + "\"";
    j += ",\"ota\":\"" + esc(otaGetStatus()) + "\"";
    j += ",\"ota_note\":\"" + esc(otaNote()) + "\"";
    j += String(",\"ota_trial\":") + (otaOnTrial() ? "true" : "false");
    j += String(",\"web_pw_default\":") + (credWebPassIsDefault() ? "true" : "false");
    j += String(",\"cfg\":{\"mode\":\"") + (s.drain ? "drain" : "fill") + "\",\"low\":" + String(s.low) + ",\"high\":" + String(s.high) +
         ",\"max_h\":" + String(s.maxH) + ",\"manual_h\":" + String(s.manualH) +
         ",\"notify\":\"" + esc(s.notify) + "\",\"senders\":\"" + esc(s.senders) + "\",\"level_from\":\"" + esc(s.levelFrom) +
         "\",\"email_cmd\":" + (s.emailCmd ? "true" : "false") + ",\"ota_auto\":" + (s.otaAuto ? "true" : "false") + "}";
    j += "}";
    return j;
}

static int rpc(const char* fn, const String& body, String& resp) {
    esp_task_wdt_reset();          // each call has its own 10 s limits; several in a row must not trip the 30 s watchdog
    WiFiClientSecure c; c.setInsecure(); c.setTimeout(10);
    HTTPClient h; h.setReuse(false); h.setTimeout(10000);
    if (!h.begin(c, zeusUrl() + "/rest/v1/rpc/" + fn)) return -101;
    h.addHeader("content-type", "application/json");
    h.addHeader("apikey", zeusAnon());
    h.addHeader("Authorization", "Bearer " + zeusAnon());
    int code = h.POST(body);
    resp = code > 0 ? h.getString() : "";
    h.end(); c.stop();
    return code;
}

static void done(const String& id, const String& error, const String& text) {
    String body = "{\"p_token\":\"" + esc(zeusToken()) + "\",\"p_id\":\"" + esc(id) + "\"";
    if (error.length()) body += ",\"p_error\":\"" + esc(error) + "\"";
    body += ",\"p_result\":{\"text\":\"" + esc(text) + "\",\"pump\":" + (isPumpAllowed() ? "true" : "false") + "}}";
    String resp;
    for (int i = 0; i < 2; i++) { int code = rpc("pump_done", body, resp); if (code == 200 || code == 204) return; delay(300); }
    addLogEntry("Zeus: could not send the answer to a command");
}

static void applySettings(JsonObjectConst c) {
    Settings n = cfg();
    n.drain     = String((const char*)(c["mode"] | "fill")) == "drain";
    n.low       = c["low"] | n.low;
    n.high      = c["high"] | n.high;
    n.maxH      = c["max_h"] | n.maxH;
    n.manualH   = c["manual_h"] | n.manualH;
    n.notify    = (const char*)(c["notify"] | "");
    n.emailCmd  = c["email_cmd"] | true;
    n.senders   = (const char*)(c["senders"] | "");
    n.levelFrom = (const char*)(c["level_from"] | n.levelFrom.c_str());
    n.otaAuto   = c["ota_auto"] | true;
    n.rev       = c["rev"] | 0;
    n.notify.trim(); n.levelFrom.trim();
    String why;
    if (cfgSave(n, &why)) evAdd("settings", "zeus", "settings " + String(n.rev) + " from Zeus: " + (n.drain ? "drain" : "fill") + " " + String(n.low) + "-" + String(n.high) + "%, limit " + String(n.maxH) + " h");
    else {
        // keep running with what we have, but remember the revision so the same refusal is not logged every poll
        Settings keep = cfg(); keep.rev = n.rev; cfgSave(keep);
        evAdd("error", "zeus", "settings from Zeus refused: " + why);
    }
}

static void poll() {
    String events = evJson(12, 2600);
    String body = "{\"p_token\":\"" + esc(zeusToken()) + "\",\"p_status\":" + zeusStatusJson() + ",\"p_events\":" + events + "}";
    String resp;
    int code = rpc("pump_poll", body, resp);
    if (code != 200) {
        if (code > 0) {
            String msg = resp.substring(0, 90); msg.replace("\"", "'");
            _status = "HTTP " + String(code) + (resp.indexOf("unknown token") >= 0 ? ": Zeus does not know this controller (link code?)" : ": " + msg);
        } else _status = "Zeus not reachable (" + String(code) + ")";
        return;
    }
    JsonDocument doc;
    if (deserializeJson(doc, resp)) { _status = "answer from Zeus not understood"; return; }
    _status = "ok"; _lastOkS = uptimeS(); _everOk = true;
    otaNetworkProven();
    evAck(doc["ack"] | 0u);
    long fast = doc["fast_s"] | 0L;          // migration 20270205; older servers leave it out
    if (fast > 0) fastFor((uint32_t)(fast > 600 ? 600 : fast));

    JsonObjectConst c = doc["cfg"];
    if (!c.isNull() && (int)(c["rev"] | 0) != cfg().rev) applySettings(c);

    for (JsonObjectConst cmd : doc["cmds"].as<JsonArrayConst>()) {
        String id = (const char*)(cmd["id"] | ""), kind = (const char*)(cmd["kind"] | "");
        long minutes = cmd["arg"]["minutes"] | 0;
        if (id.length() == 0) continue;
        if (kind == "on")        done(id, "", ctlOn(SRC_ZEUS, minutes));
        else if (kind == "off")  done(id, "", ctlOff(SRC_ZEUS, minutes));
        else if (kind == "auto") done(id, "", ctlAuto(SRC_ZEUS));
        else if (kind == "level") {
            // 2.0.3: a tank level Zeus received from Agbot (webhook / hourly export). Same rules as a level email.
            int pct = cmd["arg"]["pct"] | -1;
            long ageS = cmd["arg"]["age_s"] | 0L;
            const char* via = cmd["arg"]["via"] | "Zeus";
            if (pct < 0 || pct > 100) done(id, "level must be 0 to 100", "");
            else { ctlLevel(pct, (uint32_t)(ageS < 0 ? 0 : ageS), true, via); done(id, "", String("tank ") + pct + "%: pump " + (isPumpAllowed() ? "ON" : "OFF")); }
        }
        else if (kind == "reboot") { done(id, "", "restarting (the pump is OFF after a restart)"); _rebootAtMs = millis() + 1500; }
        else if (kind == "ota_check") {
            bool newer = false;
            String st = otaCheck(false, &newer, true);
            if (newer && isPumpAllowed()) done(id, "", st + ": stop the pump first, then check again");
            else if (newer) { done(id, "", st + ": installing now, back in about a minute"); otaInstallPending(); }
            else done(id, st.startsWith("check failed") ? st : String(""), st);
        } else done(id, "this firmware does not know \"" + kind + "\"", "");
        _soon = true;      // report the new state at once
        fastFor(60);       // and stay quick for the follow-ups
    }
}

void zeusLinkProcess() {
    if (_rebootAtMs && millis() > _rebootAtMs) { setPumpAllowed(false); delay(200); ESP.restart(); }
    if (!zeusLinked() || WiFi.status() != WL_CONNECTED) return;
    // fast while the pump runs (runs and their end show up in Zeus), while Zeus asks for it, or while Zeus is not answering;
    // otherwise idle. Anything that changes here (level, pump on/off, page orders) still reports at once via zeusPollSoon().
    bool fast = isPumpAllowed() || (int32_t)(_fastUntilMs - millis()) > 0 || _status != "ok";
    uint32_t every = (uint32_t)(fast ? ZEUS_POLL_S : ZEUS_IDLE_S) * 1000UL;
    if (!_soon && millis() - _lastPollMs < every) return;
    if (_soon && millis() - _lastPollMs < 1500) return;      // never more than one call every 1.5 s
    _soon = false; _lastPollMs = millis();
    poll();
}
