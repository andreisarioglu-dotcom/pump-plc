#include "web_server.h"
#include "pump_controller.h"
#include "system_health.h"
#include "control.h"
#include "store.h"
#include "mailbox.h"
#include "zeus_link.h"
#include "ota_update.h"
#include "config.h"
#include <ESPAsyncWebServer.h>
#include <WiFi.h>
#include <esp_system.h>
#include <atomic>

static AsyncWebServer _server(WEB_PORT);
// orders from the page are run in loop(), never inside an async handler
static std::atomic<int>  _pendingCommand(0);     // 0 none · 1 on · 2 off · 3 auto
static std::atomic<long> _pendingMinutes(0);
static std::atomic<bool> _pendingReboot(false);
static String _sessionToken;                     // iOS Safari does not resend Basic Auth on fetch(): cookie instead

static const char DASHBOARD_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PUMP-PLC</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:-apple-system,BlinkMacSystemFont,sans-serif;background:#0f172a;color:#e2e8f0;padding:12px;max-width:560px;margin:auto}
h1{font-size:1rem;color:#64748b;margin-bottom:12px;text-align:center;letter-spacing:.05em}
.card{background:#1e293b;border-radius:14px;padding:16px;margin-bottom:10px}
.pv{text-align:center;font-size:3.4rem;font-weight:900;line-height:1.1}
.on{color:#4ade80}.off{color:#f87171}
.pm{text-align:center;font-size:.9rem;color:#94a3b8;margin-top:4px}
.btn{display:block;width:100%;padding:14px;border:0;border-radius:10px;font-size:1rem;font-weight:700;margin:6px 0;touch-action:manipulation}
.btn:active{opacity:.75}
.b1{background:#4ade80;color:#052e16}.b2{background:#f87171;color:#3b0005}.b3{background:#60a5fa;color:#0c1a33}.b4{background:#334155;color:#e2e8f0}
.row{display:flex;justify-content:space-between;align-items:center;gap:10px;padding:6px 0;border-bottom:1px solid #334155;font-size:.86rem}
.row:last-child{border:0}
.l{color:#94a3b8}.v{text-align:right;max-width:64%;overflow-wrap:anywhere}
.sec{font-size:.72rem;color:#64748b;text-transform:uppercase;letter-spacing:.06em;margin-bottom:8px}
.warn{background:#78350f;border-radius:8px;padding:10px;margin-top:8px;font-size:.82rem;line-height:1.45}
.log{font-size:.76rem;padding:4px 0;border-bottom:1px solid #263449;color:#94a3b8;overflow-wrap:anywhere}
input,select{background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:7px;font-size:16px;max-width:100%}
input[type=number]{width:5rem;text-align:right}
input.w{width:100%;margin-top:4px}
small{color:#64748b;display:block;margin-top:2px;line-height:1.4}
</style></head><body>
<h1>PUMP-PLC <span id="fw"></span></h1>
<div class="card"><div class="pv" id="pv">--</div><div class="pm" id="pm">--</div><div id="warn"></div></div>
<div class="card">
  <button class="btn b1" onclick="cmd('on')">PUMP ON</button>
  <button class="btn b2" onclick="cmd('off')">PUMP OFF</button>
  <button class="btn b3" onclick="cmd('auto')">AUTOMATIC</button>
  <div class="row"><span class="l">On for a set time</span><span class="v"><input id="mins" type="number" min="1" max="1440" placeholder="min"> <button class="btn b4" style="display:inline;width:auto;padding:8px 14px" onclick="timed()">Start</button></span></div>
</div>
<div class="card"><div class="sec">Now</div>
  <div class="row"><span class="l">Tank level</span><span class="v" id="lv">--</span></div>
  <div class="row"><span class="l">Zeus</span><span class="v" id="zs">--</span></div>
  <div class="row"><span class="l">Mailbox</span><span class="v" id="ms">--</span></div>
  <div class="row"><span class="l">WiFi</span><span class="v" id="wf">--</span></div>
  <div class="row"><span class="l">Running since</span><span class="v" id="up">--</span></div>
  <div class="row"><span class="l">Firmware update</span><span class="v" id="ot">--</span></div>
</div>
<div class="card"><div class="sec">Events</div><div id="lg"></div></div>
<div class="card"><div class="sec">How the pump follows the level</div>
  <div id="zn" class="warn" style="display:none;margin:0 0 8px">Linked to Zeus: change these in Zeus (Settings &rsaquo; Integrations &rsaquo; Pump controller). A change made here is replaced the next time they are saved in Zeus.</div>
  <div class="row"><span class="l">Pump is for</span><span class="v"><select id="s-mode"><option value="fill">filling the tank</option><option value="drain">emptying the tank</option></select></span></div>
  <div class="row"><span class="l">Low level</span><span class="v"><input id="s-low" type="number" min="1" max="99"> %</span></div>
  <div class="row"><span class="l">High level</span><span class="v"><input id="s-high" type="number" min="1" max="99"> %</span></div>
  <div class="row"><span class="l">Longest run</span><span class="v"><input id="s-max" type="number" min="1" max="72"> h</span></div>
  <div class="row"><span class="l">Manual goes back to automatic after</span><span class="v"><input id="s-man" type="number" min="1" max="72"> h</span></div>
  <div class="row"><span class="l">Level emails come from</span><span class="v"><input id="s-from" maxlength="64"></span></div>
  <div class="row"><span class="l">Send notifications to</span><span class="v"><input id="s-notify" maxlength="80" type="email"></span></div>
  <div class="row"><span class="l">Commands by email</span><span class="v"><input id="s-cmd" type="checkbox"></span></div>
  <div><span class="l" style="font-size:.86rem">Who else may send commands</span><input class="w" id="s-senders" maxlength="300" placeholder="jim@farm.com, @farm.com.au"><small>The notification address can always send them. Everyone else is ignored.</small></div>
  <div class="row"><span class="l">Install updates by itself</span><span class="v"><input id="s-ota" type="checkbox"></span></div>
  <button class="btn b3" onclick="saveSettings()">Save</button>
</div>
<div class="card"><div class="sec">Link to Zeus</div>
  <small>In Zeus: Settings &rsaquo; Integrations &rsaquo; Pump controller &rsaquo; Link code. Paste it here once.</small>
  <input class="w" id="link" placeholder="https://...#...#pump_..." autocomplete="off">
  <button class="btn b3" onclick="post('/api/link',{code:val('link')},'Link saved')">Save link</button>
</div>
<div class="card"><div class="sec">Mailbox of the controller (Gmail)</div>
  <input class="w" id="m-addr" type="email" placeholder="address" autocomplete="off">
  <input class="w" id="m-pass" type="password" placeholder="app password (empty = keep)" autocomplete="new-password">
  <button class="btn b3" onclick="post('/api/mailbox',{addr:val('m-addr'),pass:val('m-pass')},'Mailbox saved')">Save mailbox</button>
</div>
<div class="card"><div class="sec">This page</div>
  <input class="w" id="w-pass" type="password" placeholder="new password for this page (6+ characters)" autocomplete="new-password">
  <button class="btn b4" onclick="post('/api/webpass',{pass:val('w-pass')},'Password changed: sign in again')">Change password</button>
  <button class="btn b4" onclick="post('/api/ota/check',{},'Checking: the controller restarts if there is a newer firmware')">Check for a firmware update</button>
  <button class="btn b4" onclick="if(confirm('Restart the controller? The pump goes OFF.'))post('/api/reboot',{},'Restarting')">Restart</button>
</div>
<script>
function $(i){return document.getElementById(i)}
function val(i){return $(i).value.trim()}
function gj(u,o){o=o||{};o.cache='no-store';o.credentials='same-origin';return fetch(u,o).then(function(r){return r.json().then(function(j){if(!r.ok)throw new Error(j.error||('HTTP '+r.status));return j},function(){if(!r.ok)throw new Error('HTTP '+r.status);return {}})})}
function post(u,d,okMsg){var b=new URLSearchParams(d);return gj(u,{method:'POST',body:b}).then(function(j){if(okMsg)alert(okMsg);refresh();load();return j}).catch(function(e){alert('Not saved: '+e.message)})}
function cmd(a){gj('/api/pump/'+a,{method:'POST'}).then(function(){setTimeout(refresh,700)}).catch(function(e){alert(e.message)})}
function timed(){var m=parseInt(val('mins'));if(!(m>=1&&m<=1440)){alert('Minutes: 1 to 1440');return}gj('/api/pump/on',{method:'POST',body:new URLSearchParams({minutes:m})}).then(function(){setTimeout(refresh,700)})}
function age(s){if(s==null)return '';if(s<90)return s+' s';if(s<5400)return Math.round(s/60)+' min';if(s<172800)return Math.round(s/3600)+' h';return Math.round(s/86400)+' days'}
function esc(t){var d=document.createElement('div');d.textContent=t;return d.innerHTML}
function update(d){
  $('fw').textContent=d.fw;
  $('pv').textContent=d.pump?'ON':'OFF';$('pv').className='pv '+(d.pump?'on':'off');
  $('pm').textContent=(d.mode==='MANUAL'?'Manual':'Automatic')+(d.pump?' · on for '+age(d.run_s):'')+(d.timer_s!=null?' · off in '+age(d.timer_s):'');
  var w=[];
  if(d.wifi_down)w.push('No WiFi right now.');
  if(d.web_pw_default)w.push('This page still has the default password: change it below.');
  if(!d.mail_set)w.push('Mailbox not set: the controller cannot read the tank level emails.');
  if(d.was_running)w.push('The pump was ON when the controller last restarted. It is OFF now.');
  if(d.ota_trial)w.push('New firmware on trial: it is kept once the controller reaches the internet.');
  $('warn').innerHTML=w.map(function(x){return '<div class="warn">'+esc(x)+'</div>'}).join('');
  $('lv').textContent=d.level==null?'no level email yet':d.level+'% · '+age(d.level_age_s)+' ago';
  $('zs').textContent=d.zeus;$('ms').textContent=d.mail+(d.mail_box?' · '+d.mail_box:'');
  $('wf').textContent=d.ssid+' · '+d.rssi+' dBm · '+d.ip;
  $('up').textContent=age(d.up_s)+' ('+d.reset+')';
  $('ot').textContent=d.ota+(d.ota_note?' · '+d.ota_note:'');
  $('lg').innerHTML=(d.log||[]).map(function(e){return '<div class="log">'+esc(e)+'</div>'}).join('')||'<div class="log">Nothing yet</div>';
  $('zn').style.display=d.zeus_linked?'block':'none';
}
function load(){gj('/api/settings').then(function(s){
  $('s-mode').value=s.mode;$('s-low').value=s.low;$('s-high').value=s.high;$('s-max').value=s.max_h;$('s-man').value=s.manual_h;
  $('s-from').value=s.level_from;$('s-notify').value=s.notify;$('s-cmd').checked=s.email_cmd;$('s-senders').value=s.senders;$('s-ota').checked=s.ota_auto;
  $('m-addr').value=s.mail_box;
}).catch(function(){setTimeout(load,2500)})}
function saveSettings(){post('/api/settings',{mode:val('s-mode'),low:val('s-low'),high:val('s-high'),max_h:val('s-max'),manual_h:val('s-man'),
  level_from:val('s-from'),notify:val('s-notify'),email_cmd:$('s-cmd').checked?1:0,senders:val('s-senders'),ota_auto:$('s-ota').checked?1:0},'Saved')}
function refresh(){gj('/api/status').then(update).catch(function(){})}
refresh();load();setInterval(refresh,4000);
</script></body></html>)HTML";

static String esc(const String& s) {
    String r; r.reserve(s.length() + 4);
    for (size_t i = 0; i < s.length(); i++) { char c = s[i]; if (c == '"' || c == '\\') { r += '\\'; r += c; } else if ((unsigned char)c < 0x20) r += ' '; else r += c; }
    return r;
}

static String buildStatusJson() {
    String j = zeusStatusJson();          // same object Zeus gets
    j.remove(j.length() - 1);             // reopen it
    j += ",\"zeus\":\"" + esc(zeusLinkStatus()) + "\"";
    j += String(",\"zeus_linked\":") + (zeusLinked() ? "true" : "false");
    j += String(",\"mail_set\":") + (mailConfigured() ? "true" : "false");
    j += String(",\"wifi_down\":") + (isWifiDown() ? "true" : "false");
    j += ",\"log\":[";
    for (int i = 0; i < getLogCount(); i++) { if (i) j += ","; const char* e = getLogEntry(i); j += "\"" + esc(String(e ? e : "")) + "\""; }
    j += "]}";
    return j;
}

static bool hasSession(AsyncWebServerRequest* req) {
    if (_sessionToken.length() == 0 || !req->hasHeader("Cookie")) return false;
    return req->header("Cookie").indexOf("PLCSESS=" + _sessionToken) >= 0;
}
static bool checkAuth(AsyncWebServerRequest* req) {
    if (hasSession(req)) return true;
    if (!req->authenticate(credWebUser().c_str(), credWebPass().c_str())) { req->requestAuthentication("PUMP-PLC"); return false; }
    return true;
}
static void sendJson(AsyncWebServerRequest* req, int code, const String& json) {
    AsyncWebServerResponse* res = req->beginResponse(code, "application/json", json);
    res->addHeader("Cache-Control", "no-store");
    req->send(res);
}
static void fail(AsyncWebServerRequest* req, const String& why) { sendJson(req, 400, "{\"ok\":false,\"error\":\"" + esc(why) + "\"}"); }
// form field from the POST body (passwords never travel in the address)
static String arg(AsyncWebServerRequest* req, const char* name) {
    if (req->hasParam(name, true)) return req->getParam(name, true)->value();
    return "";
}
static void newSession() {
    _sessionToken = "";
    for (int i = 0; i < 4; i++) { char h[9]; snprintf(h, sizeof(h), "%08lx", (unsigned long)esp_random()); _sessionToken += h; }
}

void webServerInit() {
    newSession();

    _server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        AsyncWebServerResponse* res = req->beginResponse(200, "text/html", DASHBOARD_HTML);
        res->addHeader("Set-Cookie", "PLCSESS=" + _sessionToken + "; Path=/; Max-Age=604800; SameSite=Strict; HttpOnly");
        res->addHeader("Cache-Control", "no-store");
        req->send(res);
    });
    _server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        sendJson(req, 200, buildStatusJson());
    });

    auto pumpCmd = [](AsyncWebServerRequest* req, int code) {
        if (!checkAuth(req)) return;
        long m = arg(req, "minutes").toInt();
        if (m < 0 || m > 1440) { fail(req, "minutes: 1 to 1440"); return; }
        _pendingMinutes = m;
        _pendingCommand = code;
        sendJson(req, 200, "{\"ok\":true}");
    };
    _server.on("/api/pump/on",   HTTP_POST, [pumpCmd](AsyncWebServerRequest* req) { pumpCmd(req, 1); });
    _server.on("/api/pump/off",  HTTP_POST, [pumpCmd](AsyncWebServerRequest* req) { pumpCmd(req, 2); });
    _server.on("/api/pump/auto", HTTP_POST, [pumpCmd](AsyncWebServerRequest* req) { pumpCmd(req, 3); });

    _server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        const Settings& s = cfg();
        String j = String("{\"mode\":\"") + (s.drain ? "drain" : "fill") + "\",\"low\":" + String(s.low) + ",\"high\":" + String(s.high) +
                   ",\"max_h\":" + String(s.maxH) + ",\"manual_h\":" + String(s.manualH) + ",\"level_from\":\"" + esc(s.levelFrom) +
                   "\",\"notify\":\"" + esc(s.notify) + "\",\"email_cmd\":" + (s.emailCmd ? "true" : "false") + ",\"senders\":\"" + esc(s.senders) +
                   "\",\"ota_auto\":" + (s.otaAuto ? "true" : "false") + ",\"mail_box\":\"" + esc(credEmail()) + "\"}";
        sendJson(req, 200, j);
    });
    _server.on("/api/settings", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        Settings n = cfg();
        n.drain = arg(req, "mode") == "drain";
        n.low = arg(req, "low").toInt(); n.high = arg(req, "high").toInt();
        n.maxH = arg(req, "max_h").toInt(); n.manualH = arg(req, "manual_h").toInt();
        n.levelFrom = arg(req, "level_from"); n.levelFrom.trim();
        n.notify = arg(req, "notify"); n.notify.trim();
        n.emailCmd = arg(req, "email_cmd").toInt() != 0;
        n.senders = arg(req, "senders"); n.senders.trim();
        n.otaAuto = arg(req, "ota_auto").toInt() != 0;
        String why;
        if (!cfgSave(n, &why)) { fail(req, why); return; }
        addLogEntry("Settings changed on this page");
        zeusPollSoon();
        sendJson(req, 200, "{\"ok\":true}");
    });
    _server.on("/api/link", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        if (!zeusSetLink(arg(req, "code"))) { fail(req, "that is not a link code (copy it whole from Zeus)"); return; }
        // a new link starts from Zeus's settings
        Settings s = cfg(); s.rev = 0; cfgSave(s);
        addLogEntry(zeusLinked() ? "Linked to Zeus" : "Link to Zeus removed");
        zeusPollSoon();
        sendJson(req, 200, "{\"ok\":true}");
    });
    _server.on("/api/mailbox", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        if (!credSetEmail(arg(req, "addr"), arg(req, "pass"))) { fail(req, "address or password not valid"); return; }
        addLogEntry("Mailbox login changed");
        mailPollNow();
        sendJson(req, 200, "{\"ok\":true}");
    });
    _server.on("/api/webpass", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        if (!credSetWebPass(arg(req, "pass"))) { fail(req, "6 to 40 characters"); return; }
        newSession();
        addLogEntry("Password of this page changed");
        sendJson(req, 200, "{\"ok\":true}");
    });
    _server.on("/api/ota/check", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        otaRequestCheck();
        sendJson(req, 200, "{\"ok\":true}");
    });
    _server.on("/api/reboot", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        _pendingReboot = true;
        sendJson(req, 200, "{\"ok\":true}");
    });
    _server.onNotFound([](AsyncWebServerRequest* req) { req->send(404, "text/plain", "Not found"); });
    _server.begin();
    Serial.println("Web server on port " + String(WEB_PORT));
}

void webServerProcess() {
    if (_pendingReboot.exchange(false)) { addLogEntry("Restart asked on this page"); setPumpAllowed(false); delay(500); ESP.restart(); }
    int cmd = _pendingCommand.exchange(0);
    if (cmd == 0) return;
    long m = _pendingMinutes.exchange(0);
    if (cmd == 1) ctlOn(SRC_WEB, m);
    else if (cmd == 2) ctlOff(SRC_WEB, m);
    else ctlAuto(SRC_WEB);
    zeusPollSoon();
}
