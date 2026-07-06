#include "ota_update.h"
#include "pump_controller.h"
#include "system_health.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <Preferences.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <atomic>

// ---------------------------------------------------------------------------
// Stato
// ---------------------------------------------------------------------------
static Preferences      _otaPrefs;
static String           _url;                 // base URL (senza slash finale)
static int              _checkHours = 6;
static bool             _enabled    = false;
static String           _status     = "Idle";
static uint32_t         _lastCheckMs = 0;
static bool             _firstCheckDone = false;
static std::atomic<bool> _checkRequested(false);

#define OTA_FIRST_CHECK_DELAY_MS  (60UL * 1000UL)       // 1 min dopo il boot
#define OTA_HTTP_TIMEOUT_MS       15000
#define OTA_DOWNLOAD_TIMEOUT_MS   (5UL * 60UL * 1000UL) // 5 min max download

// ---------------------------------------------------------------------------
// NVS
// ---------------------------------------------------------------------------
void otaInit() {
    _otaPrefs.begin("ota", true);
    _url        = _otaPrefs.getString("url", OTA_MANIFEST_URL);
    _checkHours = _otaPrefs.getInt("check_h", OTA_CHECK_INTERVAL_H);
    _enabled    = _otaPrefs.getBool("enabled", false);
    _otaPrefs.end();

    while (_url.endsWith("/")) _url.remove(_url.length() - 1);
    if (_checkHours < 1 || _checkHours > 168) _checkHours = 6;

    Serial.printf("[OTA] FW v%s — %s, check ogni %dh, url '%s'\n",
                  FW_VERSION, _enabled ? "ENABLED" : "disabled",
                  _checkHours, _url.c_str());
}

String otaGetUrl()        { return _url; }
int    otaGetCheckHours() { return _checkHours; }
bool   otaGetEnabled()    { return _enabled; }
String otaGetStatus()     { return _status; }

bool otaSetSettings(const String& url, int checkHours, bool enabled) {
    String u = url;
    u.trim();
    while (u.endsWith("/")) u.remove(u.length() - 1);
    if (checkHours < 1 || checkHours > 168) return false;
    if (enabled && !u.startsWith("http")) return false;   // https consigliato
    if (u.length() > 200) return false;

    _url = u;
    _checkHours = checkHours;
    _enabled = enabled;

    _otaPrefs.begin("ota", false);
    _otaPrefs.putString("url", _url);
    _otaPrefs.putInt("check_h", _checkHours);
    _otaPrefs.putBool("enabled", _enabled);
    _otaPrefs.end();
    Serial.printf("[OTA] Settings: %s, %dh, '%s'\n",
                  _enabled ? "enabled" : "disabled", _checkHours, _url.c_str());
    return true;
}

void otaRequestCheck() { _checkRequested = true; }

// ---------------------------------------------------------------------------
// HTTP helpers
// ---------------------------------------------------------------------------
static bool _httpGetText(const String& url, String& out) {
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(OTA_HTTP_TIMEOUT_MS);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (!http.begin(client, url)) return false;
    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        _status = "Failed: HTTP " + String(code) + " on version.txt";
        http.end();
        return false;
    }
    out = http.getString();
    http.end();
    out.trim();
    // version.txt: considera solo la prima riga
    int nl = out.indexOf('\n');
    if (nl >= 0) out = out.substring(0, nl);
    out.trim();
    return true;
}

// Scarica <url> e lo scrive nello slot OTA inattivo. true = ok (poi reboot).
static bool _downloadAndFlash(const String& url) {
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(OTA_HTTP_TIMEOUT_MS);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (!http.begin(client, url)) { _status = "Failed: bad firmware URL"; return false; }

    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        _status = "Failed: HTTP " + String(code) + " on firmware.bin";
        http.end();
        return false;
    }

    int len = http.getSize();   // -1 se chunked
    if (!Update.begin(len > 0 ? (size_t)len : UPDATE_SIZE_UNKNOWN)) {
        _status = "Failed: not enough OTA space";
        http.end();
        return false;
    }

    WiFiClient* stream = http.getStreamPtr();
    uint8_t buf[1024];
    size_t written = 0;
    uint32_t t0 = millis();
    uint32_t lastData = millis();

    while (http.connected() && (len < 0 || (int)written < len)) {
        if (millis() - t0 > OTA_DOWNLOAD_TIMEOUT_MS) {
            _status = "Failed: download timeout";
            Update.abort(); http.end(); return false;
        }
        esp_task_wdt_reset();   // download lungo: tieni vivo il watchdog

        size_t avail = stream->available();
        if (avail == 0) {
            if (millis() - lastData > OTA_HTTP_TIMEOUT_MS) {
                _status = "Failed: stream stalled";
                Update.abort(); http.end(); return false;
            }
            delay(10);
            continue;
        }
        lastData = millis();
        size_t n = stream->readBytes(buf, min(avail, sizeof(buf)));
        if (n > 0 && Update.write(buf, n) != n) {
            _status = "Failed: flash write error";
            Update.abort(); http.end(); return false;
        }
        written += n;
        if (len < 0 && !http.connected()) break;   // chunked: fine stream
    }
    http.end();

    if (!Update.end(true)) {   // true = accetta anche UPDATE_SIZE_UNKNOWN
        _status = "Failed: " + String(Update.errorString());
        return false;
    }
    Serial.printf("[OTA] Flash OK: %u byte\n", (unsigned)written);
    return true;
}

// ---------------------------------------------------------------------------
// Check completo (bloccante — chiamato solo dal loop)
// ---------------------------------------------------------------------------
static void _doCheck() {
    if (_url.length() == 0) { _status = "No URL configured"; return; }
    if (WiFi.status() != WL_CONNECTED) { _status = "No WiFi"; return; }

    _status = "Checking...";
    Serial.println("[OTA] Check " + _url + "/version.txt");

    // Cache-buster: raw.githubusercontent.com (CDN Fastly) tiene i file in
    // cache ~5 min. Una query string unica forza il fetch della versione fresca.
    String bust = "?nc=" + String((uint32_t)millis()) + String((uint32_t)esp_random());

    String remoteVer;
    if (!_httpGetText(_url + "/version.txt" + bust, remoteVer)) {
        Serial.println("[OTA] " + _status);
        return;
    }
    if (remoteVer.length() == 0 || remoteVer.length() > 32) {
        _status = "Failed: invalid version.txt";
        return;
    }

    if (remoteVer == FW_VERSION) {
        _status = "Up to date (v" + String(FW_VERSION) + ")";
        Serial.println("[OTA] " + _status);
        return;
    }

    // Versione diversa → aggiorna
    _status = "Updating to v" + remoteVer + "...";
    addLogEntry(("OTA: updating v" + String(FW_VERSION) + " -> v" + remoteVer).c_str());
    Serial.println("[OTA] " + _status);

    // Sicurezza: pompa OFF prima del flash (il reboot la lascerebbe comunque
    // a riposo, ma meglio spegnerla in modo ordinato prima)
    setPumpAllowed(false);

    if (_downloadAndFlash(_url + "/firmware.bin" + bust)) {
        _status = "Success - rebooting";
        addLogEntry(("OTA: success, rebooting to v" + remoteVer).c_str());
        Serial.println("[OTA] Success — riavvio in 2s");
        delay(2000);
        ESP.restart();
    } else {
        addLogEntry(("OTA failed: " + _status).c_str());
        Serial.println("[OTA] " + _status);
    }
}

// ---------------------------------------------------------------------------
// otaProcess — dal loop()
// ---------------------------------------------------------------------------
void otaProcess() {
    // Check manuale richiesto dalla dashboard
    if (_checkRequested.exchange(false)) {
        _doCheck();
        _lastCheckMs = millis();
        _firstCheckDone = true;
        return;
    }

    if (!_enabled) return;

    // Primo check automatico 1 min dopo il boot, poi ogni _checkHours ore
    uint32_t interval = _firstCheckDone
        ? (uint32_t)_checkHours * 3600000UL
        : OTA_FIRST_CHECK_DELAY_MS;

    if (millis() - _lastCheckMs > interval) {
        _doCheck();
        _lastCheckMs = millis();
        _firstCheckDone = true;
    }
}
