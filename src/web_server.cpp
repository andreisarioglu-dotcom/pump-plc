#include "web_server.h"
#include "pump_controller.h"
#include "system_health.h"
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
<html lang="it">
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
  <button class="btn b-on"   id="b-on"   onclick="cmd('on')">POMPA ON</button>
  <button class="btn b-off"  id="b-off"  onclick="cmd('off')">POMPA OFF</button>
  <button class="btn b-auto" id="b-auto" onclick="cmd('auto')">MODALITÀ AUTO</button>
</div>

<div class="card">
  <div class="sec">Stato sistema</div>
  <div class="row"><span class="lbl">Ultimo AgBot</span><span class="val" id="la">--</span></div>
  <div class="row"><span class="lbl">WiFi RSSI</span><span class="val" id="ri">--</span></div>
  <div class="row"><span class="lbl">IP locale</span><span class="val" id="ip">--</span></div>
  <div class="row"><span class="lbl">Uptime</span><span class="val" id="up">--</span></div>
  <div id="ec"></div>
</div>

<div class="card">
  <div class="sec">Ultimi eventi</div>
  <div id="lg"></div>
</div>

<script>
var stale=false;
function cmd(a){
  if(stale&&a!=='auto'){alert('Comando rifiutato: watchdog STALE_DATA attivo.\nRisolvi il problema di connessione AgBot prima di accendere la pompa.');return;}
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
  document.getElementById('la').textContent=d.lastAgbot||'Nessuno';
  document.getElementById('ri').textContent=d.rssi+' dBm';
  document.getElementById('ip').textContent=d.ip||'--';
  document.getElementById('up').textContent=d.uptime;
  document.getElementById('ec').innerHTML=(d.errors&&d.errors.length)?d.errors.map(e=>'<div class="err">⚠ '+e+'</div>').join(''):'';
  document.getElementById('lg').innerHTML=(d.log&&d.log.length)?d.log.map(e=>'<div class="log-line">'+e+'</div>').join(''):'<div class="log-line" style="color:#1e3a5f">Nessun evento</div>';
  ['b-on','b-off'].forEach(id=>{
    var b=document.getElementById(id);
    b.className=b.className.replace(' b-disabled','')+(stale?' b-disabled':'');
  });
}
function refresh(){fetch('/api/status').then(r=>r.json()).then(update).catch(()=>{});}
refresh();
setInterval(refresh,5000);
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

    String lastAgbot = "Nessuno";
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
    json += "]}";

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
        addLogEntry("Cmd web rifiutato: watchdog STALE_DATA attivo");
        return;
    }

    switch (cmd) {
        case 1:  // PUMP ON
            setPumpAllowed(true);
            enterManualMode();
            addLogEntry(("Web: POMPA ON (MANUAL) — " + ntpGetTimestamp()).c_str());
            break;
        case 2:  // PUMP OFF
            setPumpAllowed(false);
            enterManualMode();
            addLogEntry(("Web: POMPA OFF (MANUAL) — " + ntpGetTimestamp()).c_str());
            break;
        case 3:  // AUTO
            setSystemState(STATE_AUTO);
            addLogEntry(("Web: torna AUTO — " + ntpGetTimestamp()).c_str());
            break;
    }
}
