#include "web_server.h"
#include "pump_controller.h"
#include "system_health.h"
#include "agbot_email_parser.h"
#include "manual_command_email.h"
#include "ota_update.h"
#include "ntp_time.h"
#include "config.h"
#include <ESPAsyncWebServer.h>
#include <WiFi.h>
#include <atomic>

static AsyncWebServer _server(WEB_PORT);
static std::atomic<int> _pendingCommand(0);  // 0=none 1=on 2=off 3=auto
static uint32_t _manualCmdMs = 0;

// ---------------------------------------------------------------------------
// HTML dashboard (singola pagina, mobile-first, dark theme)
// ---------------------------------------------------------------------------
static const char DASHBOARD_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>PUMP-PLC</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:-apple-system,BlinkMacSystemFont,sans-serif;background:#0f172a;color:#e2e8f0;padding:12px;min-height:100vh}
h1{font-size:1.1rem;color:#64748b;margin-bottom:12px;text-align:center;letter-spacing:.05em}
.card{background:#1e293b;border-radius:14px;padding:16px;margin-bottom:10px}
.pump-val{text-align:center;font-size:3.5rem;font-weight:900;line-height:1.1}
.p-on{color:#4ade80}.p-off{color:#f87171}
.pump-mode{text-align:center;font-size:.9rem;color:#94a3b8;margin-top:4px}
.m-manual{color:#fbbf24}.m-stale{color:#f87171;font-weight:700}
.btn{display:block;width:100%;padding:14px;border:none;border-radius:10px;font-size:1rem;font-weight:700;cursor:pointer;margin:6px 0;letter-spacing:.04em;transition:opacity .15s}
.btn:active{opacity:.75}
.b-on{background:#4ade80;color:#052e16}.b-off{background:#f87171;color:#3b0005}.b-auto{background:#60a5fa;color:#0c1a33}
.b-disabled{opacity:.35;pointer-events:none}
.row{display:flex;justify-content:space-between;align-items:center;padding:5px 0;border-bottom:1px solid #334155;font-size:.84rem}
.row:last-child{border:none}
.lbl{color:#64748b}.val{text-align:right;max-width:62%}
.err{background:#7f1d1d;border-radius:8px;padding:10px;margin-top:8px;font-size:.8rem;line-height:1.5}
.sec{font-size:.7rem;color:#475569;text-transform:uppercase;letter-spacing:.06em;margin-bottom:8px}
.log-line{font-size:.75rem;padding:3px 0;border-bottom:1px solid #1e293b;color:#64748b}
.log-line:last-child{border:none}
</style>
</head>
<body>
<h1>PUMP-PLC</h1>

<div class="card">
  <div class="pump-val" id="pv">--</div>
  <div class="pump-mode" id="pm">--</div>
</div>

<div class="card">
  <button class="btn b-on"   id="b-on"   onclick="cmd('on')">PUMP ON</button>
  <button class="btn b-off"  id="b-off"  onclick="cmd('off')">PUMP OFF</button>
  <button class="btn b-auto" id="b-auto" onclick="cmd('auto')">AUTO MODE</button>
</div>

<div class="card">
  <div class="sec">System status</div>
  <div class="row"><span class="lbl">Last AgBot</span><span class="val" id="la">--</span></div>
  <div class="row"><span class="lbl">WiFi RSSI</span><span class="val" id="ri">--</span></div>
  <div class="row"><span class="lbl">Local IP</span><span class="val" id="ip">--</span></div>
  <div class="row"><span class="lbl">Uptime</span><span class="val" id="up">--</span></div>
  <div id="ec"></div>
</div>

<div class="card">
  <div class="sec">Recent events</div>
  <div id="lg"></div>
</div>

<div class="card">
  <div class="sec">AgBot Status</div>
  <div class="row"><span class="lbl">Last reading</span><span class="val" id="ag-pct">--</span></div>
  <div class="row"><span class="lbl">Last update</span><span class="val" id="ag-age">--</span></div>
  <div class="row"><span class="lbl">Data status</span><span class="val" id="ag-fresh">--</span></div>
</div>

<div class="card">
  <div class="sec">AgBot Settings</div>
  <div class="row"><span class="lbl">Low threshold (pump ON)</span><span class="val"><input id="ag-low" type="number" min="1" max="99" style="width:4rem;background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:4px;text-align:right"> %</span></div>
  <div class="row"><span class="lbl">High threshold (pump OFF)</span><span class="val"><input id="ag-high" type="number" min="1" max="99" style="width:4rem;background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:4px;text-align:right"> %</span></div>
  <div class="row"><span class="lbl">Pump ON max runtime</span><span class="val"><input id="ag-maxh" type="number" min="1" max="72" style="width:4rem;background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:4px;text-align:right"> h</span></div>
  <button class="btn b-auto" style="margin-top:8px" onclick="saveAgbotSettings()">Save Settings</button>
</div>

<div class="card">
  <div class="sec">Email Settings</div>
  <div class="row"><span class="lbl">Command sender<br><small style="color:#475569">commands accepted only from this address</small></span>
    <span class="val"><input id="em-cmd" type="text" maxlength="64" style="width:11rem;background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:4px"></span></div>
  <div class="row"><span class="lbl">AgBot sender<br><small style="color:#475569">domain or address of level emails</small></span>
    <span class="val"><input id="em-agbot" type="text" maxlength="64" style="width:11rem;background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:4px"></span></div>
  <button class="btn b-auto" style="margin-top:8px" onclick="saveEmailSettings()">Save Email Settings</button>
</div>

<div class="card">
  <div class="sec">Firmware (Remote OTA)</div>
  <div class="row"><span class="lbl">Current version</span><span class="val" id="ota-ver">--</span></div>
  <div class="row"><span class="lbl">Status</span><span class="val" id="ota-status">--</span></div>
  <div class="row"><span class="lbl">Update URL<br><small style="color:#475569">serves version.txt + firmware.bin</small></span>
    <span class="val"><input id="ota-url" type="text" maxlength="200" style="width:11rem;background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:4px"></span></div>
  <div class="row"><span class="lbl">Check interval</span><span class="val"><input id="ota-h" type="number" min="1" max="168" style="width:4rem;background:#0f172a;color:#e2e8f0;border:1px solid #334155;border-radius:6px;padding:4px;text-align:right"> h</span></div>
  <div class="row"><span class="lbl">Auto update</span><span class="val"><input id="ota-en" type="checkbox"></span></div>
  <button class="btn b-auto" style="margin-top:8px" onclick="saveOtaSettings()">Save OTA Settings</button>
  <button class="btn b-on" style="margin-top:4px" onclick="otaCheckNow()">Check for Update Now</button>
</div>

<script>
var stale=false;
function cmd(a){
  if(stale&&a!=='auto'){alert('Command rejected: STALE_DATA watchdog active.\nFix the AgBot connection problem before turning the pump on.');return;}
  fetch('/api/pump/'+a,{method:'POST'}).then(r=>r.json()).then(update).catch(console.error);
}
function update(d){
  stale=d.mode==='STALE_DATA';
  var pv=document.getElementById('pv');
  pv.textContent=d.pumpOn?'ON':'OFF';
  pv.className='pump-val '+(d.pumpOn?'p-on':'p-off');
  var pm=document.getElementById('pm');
  pm.textContent=d.mode;
  pm.className='pump-mode'+(d.mode==='MANUAL'?' m-manual':d.mode==='STALE_DATA'?' m-stale':'');
  document.getElementById('la').textContent=d.lastAgbot||'None';
  document.getElementById('ri').textContent=d.rssi+' dBm';
  document.getElementById('ip').textContent=d.ip||'--';
  document.getElementById('up').textContent=d.uptime;
  document.getElementById('ec').innerHTML=(d.errors&&d.errors.length)?d.errors.map(e=>'<div class="err">⚠ '+e+'</div>').join(''):'';
  document.getElementById('lg').innerHTML=(d.log&&d.log.length)?d.log.map(e=>'<div class="log-line">'+e+'</div>').join(''):'<div class="log-line" style="color:#1e3a5f">No events</div>';
  ['b-on','b-off'].forEach(id=>{
    var b=document.getElementById(id);
    b.className=b.className.replace(' b-disabled','')+(stale?' b-disabled':'');
  });
  document.getElementById('ag-pct').textContent=d.agbot_never?'Never':d.agbot_pct+'%';
  document.getElementById('ag-age').textContent=d.agbot_never?'Never':fmtAge(d.agbot_sec);
  var agF=document.getElementById('ag-fresh');
  agF.textContent=d.agbot_fresh?'Fresh':'STALE';
  agF.style.color=d.agbot_fresh?'#4ade80':'#fbbf24';
}
function fmtAge(sec){
  if(sec<0)return 'Never';
  if(sec<60)return sec+'s ago';
  if(sec<3600)return Math.floor(sec/60)+'min ago';
  if(sec<86400)return Math.floor(sec/3600)+'h ago';
  return Math.floor(sec/86400)+'d ago';
}
function loadAgbotSettings(){
  fetch('/api/agbot/settings').then(r=>r.json()).then(d=>{
    document.getElementById('ag-low').value=d.low_pct;
    document.getElementById('ag-high').value=d.high_pct;
    document.getElementById('ag-maxh').value=d.pump_max_h;
  }).catch(console.error);
}
function saveAgbotSettings(){
  var low=parseInt(document.getElementById('ag-low').value);
  var high=parseInt(document.getElementById('ag-high').value);
  var maxH=parseInt(document.getElementById('ag-maxh').value);
  fetch('/api/agbot/settings?low_pct='+low+'&high_pct='+high+'&pump_max_h='+maxH,{method:'POST'})
    .then(r=>r.json()).then(r=>{
      if(r.ok){loadAgbotSettings();alert('Settings saved');}
      else alert('Error: '+r.error);
    }).catch(console.error);
}
function loadEmailSettings(){
  fetch('/api/email/settings').then(r=>r.json()).then(d=>{
    document.getElementById('em-cmd').value=d.cmd_from;
    document.getElementById('em-agbot').value=d.agbot_from;
  }).catch(console.error);
}
function saveEmailSettings(){
  var cmd=encodeURIComponent(document.getElementById('em-cmd').value.trim());
  var ag=encodeURIComponent(document.getElementById('em-agbot').value.trim());
  fetch('/api/email/settings?cmd_from='+cmd+'&agbot_from='+ag,{method:'POST'})
    .then(r=>r.json()).then(r=>{
      if(r.ok){loadEmailSettings();alert('Email settings saved');}
      else alert('Error: '+r.error);
    }).catch(console.error);
}
function loadOtaSettings(){
  fetch('/api/ota/settings').then(r=>r.json()).then(d=>{
    document.getElementById('ota-ver').textContent='v'+d.version;
    document.getElementById('ota-status').textContent=d.status;
    document.getElementById('ota-url').value=d.url;
    document.getElementById('ota-h').value=d.check_h;
    document.getElementById('ota-en').checked=d.enabled;
  }).catch(console.error);
}
function saveOtaSettings(){
  var url=encodeURIComponent(document.getElementById('ota-url').value.trim());
  var h=parseInt(document.getElementById('ota-h').value);
  var en=document.getElementById('ota-en').checked?1:0;
  fetch('/api/ota/settings?url='+url+'&check_h='+h+'&enabled='+en,{method:'POST'})
    .then(r=>r.json()).then(r=>{
      if(r.ok){loadOtaSettings();alert('OTA settings saved');}
      else alert('Error: '+r.error);
    }).catch(console.error);
}
function otaCheckNow(){
  fetch('/api/ota/check',{method:'POST'}).then(r=>r.json()).then(r=>{
    alert('Update check started. The device may reboot if an update is found.');
    setTimeout(loadOtaSettings,4000);
    setTimeout(loadOtaSettings,15000);
  }).catch(console.error);
}
function refresh(){fetch('/api/status').then(r=>r.json()).then(update).catch(()=>{});}
refresh();
loadAgbotSettings();
loadEmailSettings();
loadOtaSettings();
setInterval(refresh,5000);
setInterval(loadOtaSettings,30000);
</script>
</body>
</html>
)HTML";

// ---------------------------------------------------------------------------
// JSON status builder
// ---------------------------------------------------------------------------
static String buildStatusJson() {
    char buf[1024];
    uint32_t upSec = millis() / 1000;
    uint32_t h = upSec / 3600, m = (upSec % 3600) / 60, s = upSec % 60;
    char uptimeStr[16];
    snprintf(uptimeStr, sizeof(uptimeStr), "%luh %02lum %02lus", (unsigned long)h, (unsigned long)m, (unsigned long)s);

    String lastAgbot = "None";
    if (getSecondsSinceAgbot() != UINT32_MAX) {
        lastAgbot = getLastAgbotTimestamp();
    }

    // Escape JSON string helper (basic)
    auto esc = [](const String& s) -> String {
        String r; r.reserve(s.length() + 4);
        for (char c : s) { if (c == '"') r += "\\\""; else if (c == '\\') r += "\\\\"; else r += c; }
        return r;
    };

    String json = "{";
    json += "\"pumpOn\":" + String(isPumpAllowed() ? "true" : "false") + ",";
    json += "\"mode\":\"" + String(systemStateToString(getSystemState())) + "\",";
    json += "\"lastAgbot\":\"" + esc(lastAgbot) + "\",";
    json += "\"rssi\":" + String(WiFi.RSSI()) + ",";
    json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
    json += "\"uptime\":\"" + String(uptimeStr) + "\",";

    // Errors
    const char* err = getActiveError();
    json += "\"errors\":[";
    if (err) json += "\"" + esc(String(err)) + "\"";
    json += "],";

    // Log (last N entries)
    json += "\"log\":[";
    int cnt = getLogCount();
    for (int i = 0; i < cnt; i++) {
        if (i) json += ",";
        const char* entry = getLogEntry(i);
        json += "\"" + esc(String(entry ? entry : "")) + "\"";
    }
    json += "],";

    // AgBot status
    int agbotPct = agbotGetLastValue();
    bool agbotNever = (agbotPct == -1);
    uint32_t agbotSec = getSecondsSinceAgbot();
    json += "\"agbot_pct\":" + String(agbotPct) + ",";
    json += "\"agbot_never\":" + String(agbotNever ? "true" : "false") + ",";
    json += "\"agbot_sec\":" + String(agbotSec == UINT32_MAX ? -1 : (int)agbotSec) + ",";
    json += "\"agbot_fresh\":" + String(agbotIsDataFresh() ? "true" : "false");
    json += "}";

    return json;
}

// ---------------------------------------------------------------------------
// Auth helper
// ---------------------------------------------------------------------------
static bool checkAuth(AsyncWebServerRequest* req) {
    if (!req->authenticate(WEB_USERNAME, WEB_PASSWORD)) {
        req->requestAuthentication("PUMP-PLC");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// webServerInit
// ---------------------------------------------------------------------------
void webServerInit() {
    // Dashboard
    _server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        req->send(200, "text/html", DASHBOARD_HTML);
    });

    // Status JSON
    _server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        req->send(200, "application/json", buildStatusJson());
    });

    // Pump commands — risponde sempre con il JSON aggiornato
    auto handlePumpCmd = [](AsyncWebServerRequest* req, int cmdCode) {
        if (!checkAuth(req)) return;
        int expected = 0;
        _pendingCommand.compare_exchange_strong(expected, cmdCode);
        // Risposta immediata con stato attuale (verrà aggiornato al prossimo loop())
        req->send(200, "application/json", buildStatusJson());
    };

    _server.on("/api/pump/on",   HTTP_POST, [handlePumpCmd](AsyncWebServerRequest* req){ handlePumpCmd(req, 1); });
    _server.on("/api/pump/off",  HTTP_POST, [handlePumpCmd](AsyncWebServerRequest* req){ handlePumpCmd(req, 2); });
    _server.on("/api/pump/auto", HTTP_POST, [handlePumpCmd](AsyncWebServerRequest* req){ handlePumpCmd(req, 3); });

    // AgBot settings — GET: lettura valori correnti
    _server.on("/api/agbot/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        String json = "{\"low_pct\":" + String(agbotGetLowPct()) +
                      ",\"high_pct\":" + String(agbotGetHighPct()) +
                      ",\"pump_max_h\":" + String(agbotGetMaxHours()) + "}";
        req->send(200, "application/json", json);
    });

    // AgBot settings — POST: validazione server-side + salvataggio NVS
    // Parametri via query string: low_pct, high_pct, pump_max_h
    _server.on("/api/agbot/settings", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        int low  = req->arg("low_pct").toInt();
        int high = req->arg("high_pct").toInt();
        int maxH = req->arg("pump_max_h").toInt();
        if (!agbotSetThresholds(low, high, maxH)) {
            req->send(400, "application/json",
                "{\"ok\":false,\"error\":\"Invalid values: low must be 1-99, high must be 1-99, low < high, hours 1-72\"}");
            return;
        }
        req->send(200, "application/json", "{\"ok\":true}");
    });

    // Email settings — GET: valori correnti
    _server.on("/api/email/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        auto esc = [](String s) { s.replace("\\", "\\\\"); s.replace("\"", "\\\""); return s; };
        String json = "{\"cmd_from\":\"" + esc(manualCmdGetSender()) +
                      "\",\"agbot_from\":\"" + esc(agbotGetSenderDomain()) + "\"}";
        req->send(200, "application/json", json);
    });

    // Email settings — POST: validazione + salvataggio NVS
    // Parametri query string: cmd_from, agbot_from
    _server.on("/api/email/settings", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        String cmdFrom   = req->arg("cmd_from");
        String agbotFrom = req->arg("agbot_from");
        if (!manualCmdSetSender(cmdFrom)) {
            req->send(400, "application/json",
                "{\"ok\":false,\"error\":\"Invalid command sender (3-64 chars, must contain @ or .)\"}");
            return;
        }
        if (!agbotSetSenderDomain(agbotFrom)) {
            req->send(400, "application/json",
                "{\"ok\":false,\"error\":\"Invalid AgBot sender (3-64 chars)\"}");
            return;
        }
        req->send(200, "application/json", "{\"ok\":true}");
    });

    // OTA settings — GET
    _server.on("/api/ota/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        auto esc = [](String s) { s.replace("\\", "\\\\"); s.replace("\"", "\\\""); return s; };
        String json = "{\"version\":\"" FW_VERSION "\",\"status\":\"" +
                      esc(otaGetStatus()) + "\",\"url\":\"" + esc(otaGetUrl()) +
                      "\",\"check_h\":" + String(otaGetCheckHours()) +
                      ",\"enabled\":" + String(otaGetEnabled() ? "true" : "false") + "}";
        req->send(200, "application/json", json);
    });

    // OTA settings — POST (query string: url, check_h, enabled)
    _server.on("/api/ota/settings", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        String url   = req->arg("url");
        int check_h  = req->arg("check_h").toInt();
        bool enabled = req->arg("enabled").toInt() != 0;
        if (!otaSetSettings(url, check_h, enabled)) {
            req->send(400, "application/json",
                "{\"ok\":false,\"error\":\"Invalid values: URL must start with http, interval 1-168h\"}");
            return;
        }
        req->send(200, "application/json", "{\"ok\":true}");
    });

    // OTA check manuale — eseguito nel loop() (mai bloccare un handler async)
    _server.on("/api/ota/check", HTTP_POST, [](AsyncWebServerRequest* req) {
        if (!checkAuth(req)) return;
        otaRequestCheck();
        req->send(200, "application/json", "{\"ok\":true}");
    });

    _server.onNotFound([](AsyncWebServerRequest* req) {
        req->send(404, "text/plain", "Not found");
    });

    _server.begin();
    Serial.println("Web server avviato su porta " + String(WEB_PORT));
}

// ---------------------------------------------------------------------------
// webServerProcess — eseguito nel loop() principale
// ---------------------------------------------------------------------------
void webServerProcess() {
    int cmd = _pendingCommand.exchange(0);
    if (cmd == 0) return;

    // Comandi manuali rifiutati in stato STALE_DATA
    if (getSystemState() == STATE_STALE_DATA && cmd != 3) {
        addLogEntry("Web command rejected: STALE_DATA watchdog active");
        return;
    }

    switch (cmd) {
        case 1:  // PUMP ON
            setPumpAllowed(true);
            enterManualMode();
            addLogEntry(("Web: PUMP ON (MANUAL) — " + ntpGetTimestamp()).c_str());
            break;
        case 2:  // PUMP OFF
            setPumpAllowed(false);
            enterManualMode();
            addLogEntry(("Web: PUMP OFF (MANUAL) — " + ntpGetTimestamp()).c_str());
            break;
        case 3:  // AUTO
            setSystemState(STATE_AUTO);
            addLogEntry(("Web: back to AUTO — " + ntpGetTimestamp()).c_str());
            break;
    }
}
