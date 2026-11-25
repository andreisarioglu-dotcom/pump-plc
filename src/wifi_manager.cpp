#include "wifi_manager.h"
#include "config.h"
#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include <Preferences.h>

// ---------------------------------------------------------------------------
// Stato
// ---------------------------------------------------------------------------
static bool           _apMode        = false;
static DNSServer      _dnsServer;
static AsyncWebServer _portal(80);
static Preferences    _wifiPrefs;

// Reboot differito: settato dal callback async /save, eseguito nel loop
// (mai riavviare dentro un handler async — la risposta HTTP deve uscire).
static volatile uint32_t _rebootAtMs = 0;

// Retry STA in AP mode: se il router era solo temporaneamente giù,
// riproviamo le credenziali salvate ogni 5 minuti.
static uint32_t _lastRetryMs = 0;
#define AP_STA_RETRY_INTERVAL_MS (5UL * 60UL * 1000UL)

// ---------------------------------------------------------------------------
// Credenziali: NVS namespace "wifi" (ssid/pass), fallback config.h
// ---------------------------------------------------------------------------
static String _ssid, _pass;

static void _loadCredentials() {
    _wifiPrefs.begin("wifi", true);
    _ssid = _wifiPrefs.getString("ssid", "");
    _pass = _wifiPrefs.getString("pass", "");
    _wifiPrefs.end();

    if (_ssid.length() == 0) {
        _ssid = WIFI_SSID;
        _pass = WIFI_PASSWORD;
        Serial.println("[WiFiMgr] Nessuna credenziale in NVS — uso config.h");
    } else {
        Serial.printf("[WiFiMgr] Credenziali NVS: SSID '%s'\n", _ssid.c_str());
    }
}

static void _saveCredentials(const String& ssid, const String& pass) {
    _wifiPrefs.begin("wifi", false);
    _wifiPrefs.putString("ssid", ssid);
    _wifiPrefs.putString("pass", pass);
    _wifiPrefs.end();
    Serial.printf("[WiFiMgr] Salvate credenziali per '%s' in NVS\n", ssid.c_str());
}

// ---------------------------------------------------------------------------
// wifiManagerConnect — tentativo STA bloccante con timeout
// ---------------------------------------------------------------------------
bool wifiManagerConnect() {
    _loadCredentials();

    WiFi.mode(WIFI_STA);
    WiFi.begin(_ssid.c_str(), _pass.c_str());
    Serial.printf("[WiFiMgr] Connessione a '%s'", _ssid.c_str());

    uint32_t t = millis();
    while (WiFi.status() != WL_CONNECTED &&
           millis() - t < WIFI_CONNECT_TIMEOUT_MS) {
        delay(500);
        Serial.print(".");
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("[WiFiMgr] Connesso: " + WiFi.localIP().toString());
        // 2.0.0: keep the working network in NVS. A later public (OTA) build has no WiFi password
        // inside, so it must find it here.
        _wifiPrefs.begin("wifi", true);
        bool stored = _wifiPrefs.getString("ssid", "").length() > 0;
        _wifiPrefs.end();
        if (!stored && _ssid.length()) _saveCredentials(_ssid, _pass);
        return true;
    }
    Serial.println("[WiFiMgr] Connessione fallita (rete non trovata o password errata)");
    return false;
}

// ---------------------------------------------------------------------------
// Pagina di provisioning (inglese, mobile-friendly)
// ---------------------------------------------------------------------------
static const char PORTAL_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PUMP-PLC WiFi Setup</title>
<style>
body{font-family:-apple-system,Segoe UI,Roboto,sans-serif;background:#111;color:#eee;
     margin:0;padding:16px;max-width:480px;margin:auto}
h1{font-size:1.3em}
.card{background:#1d1d1f;border-radius:10px;padding:14px;margin:12px 0}
.net{padding:10px;border-bottom:1px solid #333;cursor:pointer;display:flex;
     justify-content:space-between}
.net:hover{background:#26262a}
input{width:100%;padding:10px;margin:6px 0 12px;border-radius:6px;border:1px solid #444;
      background:#0c0c0d;color:#eee;box-sizing:border-box;font-size:1em}
button{width:100%;padding:12px;border:0;border-radius:8px;background:#0a84ff;color:#fff;
       font-size:1em;font-weight:600;cursor:pointer}
button.sec{background:#333;margin-top:8px}
.dim{color:#888;font-size:.85em}
</style></head><body>
<h1>PUMP-PLC &mdash; WiFi Setup</h1>
<p class="dim">The controller could not join the configured WiFi network.
Select your network below, enter its password and save. The device will
reboot and connect. The pump stays OFF while in setup mode.</p>
<div class="card">
  <b>Available networks</b>
  <div id="nets" class="dim">Scanning&hellip;</div>
  <button class="sec" onclick="scan()">Rescan</button>
</div>
<div class="card">
  <form method="POST" action="/save">
    <label>Network name (SSID)</label>
    <input name="ssid" id="ssid" maxlength="32" required>
    <label>Password</label>
    <input name="pass" id="pass" type="password" maxlength="63">
    <button type="submit">Save &amp; Reboot</button>
  </form>
</div>
<script>
function scan(){
  document.getElementById('nets').textContent='Scanning…';
  fetch('/scan').then(r=>r.json()).then(list=>{
    const d=document.getElementById('nets');
    if(!list.length){d.textContent='No networks found (try Rescan)';return;}
    d.innerHTML='';
    list.forEach(n=>{
      const e=document.createElement('div');
      e.className='net';
      e.innerHTML='<span>'+(n.enc?'🔒 ':'🔓 ')+n.ssid+
                  '</span><span class="dim">'+n.rssi+' dBm</span>';
      e.onclick=()=>{document.getElementById('ssid').value=n.ssid;
                     document.getElementById('pass').focus();};
      d.appendChild(e);
    });
  }).catch(()=>setTimeout(scan,2000));
}
scan();
</script></body></html>)HTML";

static const char SAVED_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PUMP-PLC</title></head>
<body style="font-family:sans-serif;background:#111;color:#eee;text-align:center;
             padding-top:60px">
<h2>Saved &#10003;</h2>
<p>The controller is rebooting and will now try to join the selected network.</p>
<p>If it fails, this setup network will reappear in about 30 seconds.</p>
</body></html>)HTML";

// ---------------------------------------------------------------------------
// /scan — JSON delle reti trovate. Scansione async per non bloccare il server.
// ---------------------------------------------------------------------------
static void _handleScan(AsyncWebServerRequest* req) {
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_FAILED) {          // nessuna scansione in corso: avviala
        WiFi.scanNetworks(true /*async*/);
        req->send(200, "application/json", "[]");
        return;
    }
    if (n == WIFI_SCAN_RUNNING) {
        req->send(200, "application/json", "[]");
        return;
    }
    String json = "[";
    for (int i = 0; i < n && i < 20; i++) {
        if (i) json += ",";
        String ssid = WiFi.SSID(i);
        ssid.replace("\\", "\\\\");
        ssid.replace("\"", "\\\"");
        json += "{\"ssid\":\"" + ssid + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
                ",\"enc\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? 1 : 0) + "}";
    }
    json += "]";
    WiFi.scanDelete();
    WiFi.scanNetworks(true);              // riavvia per il prossimo refresh
    req->send(200, "application/json", json);
}

// ---------------------------------------------------------------------------
// wifiManagerStartAP
// ---------------------------------------------------------------------------
void wifiManagerStartAP() {
    _apMode = true;

    // AP_STA: l'AP serve il portal, la STA permette scan + retry credenziali
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(AP_SSID, AP_PASSWORD);
    delay(100);
    IPAddress apIP = WiFi.softAPIP();     // default 192.168.4.1
    Serial.printf("[WiFiMgr] AP provisioning attivo: SSID '%s' pass '%s' IP %s\n",
                  AP_SSID, AP_PASSWORD, apIP.toString().c_str());

    // Captive portal: DNS wildcard → tutte le richieste puntano all'ESP
    _dnsServer.start(53, "*", apIP);

    // Prima scansione subito, così la pagina ha già risultati
    WiFi.scanNetworks(true);

    _portal.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
        req->send(200, "text/html", PORTAL_HTML);
    });

    _portal.on("/scan", HTTP_GET, _handleScan);

    _portal.on("/save", HTTP_POST, [](AsyncWebServerRequest* req) {
        String ssid, pass;
        if (req->hasParam("ssid", true)) ssid = req->getParam("ssid", true)->value();
        if (req->hasParam("pass", true)) pass = req->getParam("pass", true)->value();
        ssid.trim();
        if (ssid.length() == 0 || ssid.length() > 32 || pass.length() > 63) {
            req->send(400, "text/plain", "Invalid SSID/password");
            return;
        }
        _saveCredentials(ssid, pass);
        req->send(200, "text/html", SAVED_HTML);
        _rebootAtMs = millis() + 1500;    // lascia uscire la risposta HTTP
    });

    // Captive portal detection (iOS/Android/Windows) + qualsiasi altra URL
    _portal.onNotFound([](AsyncWebServerRequest* req) {
        req->redirect("http://" + WiFi.softAPIP().toString() + "/");
    });

    _portal.begin();
    Serial.println("[WiFiMgr] Portal: connettiti all'AP e apri http://192.168.4.1");
}

// ---------------------------------------------------------------------------
// wifiManagerProcess — da chiamare nel loop()
// ---------------------------------------------------------------------------
void wifiManagerProcess() {
    if (!_apMode) return;

    _dnsServer.processNextRequest();

    // Reboot differito dopo /save
    if (_rebootAtMs != 0 && millis() > _rebootAtMs) {
        Serial.println("[WiFiMgr] Riavvio con nuove credenziali...");
        delay(100);
        ESP.restart();
    }

    // Retry periodico: se il router era solo giù, riconnetti e riavvia pulito
    if (millis() - _lastRetryMs > AP_STA_RETRY_INTERVAL_MS) {
        _lastRetryMs = millis();
        Serial.println("[WiFiMgr] Retry STA con credenziali salvate...");
        WiFi.begin(_ssid.c_str(), _pass.c_str());
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("[WiFiMgr] STA connessa mentre in AP mode — riavvio pulito");
        delay(100);
        ESP.restart();
    }
}

bool wifiManagerIsAPMode() { return _apMode; }
