#include "ota_update.h"
#include "pump_controller.h"
#include "system_health.h"
#include "control.h"
#include "events.h"
#include "store.h"
#include "text_parse.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <atomic>

// The Arduino core marks a freshly booted image valid by itself unless this returns true. We decide
// (otaNetworkProven / trial timeout), so a bootloader with rollback support also reverts a crash loop.
extern "C" bool verifyRollbackLater() { return true; }

#define OTA_TRIAL_S       (10UL * 60UL)
#define OTA_MAX_BOOTS     4
#define OTA_FIRST_CHECK_S 90
#define OTA_CHECK_EVERY_S (6UL * 3600UL)
#define OTA_RETRY_BUSY_S  (30UL * 60UL)

static String _url, _status = "not checked yet", _note;
static bool   _trial = false; static String _prevLabel, _fromVer;
static std::atomic<bool> _checkRequested(false);
static uint32_t _nextCheckS = OTA_FIRST_CHECK_S;
static String _pendVer, _pendMd5; static int _pendSize = 0;

static void prefsPut(const char* key, const String& v) { Preferences p; p.begin("ota", false); p.putString(key, v); p.end(); }

String otaGetStatus() { return _status; }
String otaGetUrl()    { return _url; }
bool   otaOnTrial()   { return _trial; }
String otaNote()      { return _note; }
void   otaRequestCheck() { _checkRequested = true; }

bool otaSetUrl(const String& in) {
    String u = in; u.trim();
    while (u.endsWith("/")) u.remove(u.length() - 1);
    if (u.length() && (!u.startsWith("https://") || u.length() > 200)) return false;
    _url = u.length() ? u : String(OTA_DEFAULT_URL);
    prefsPut("url2", u);
    return true;
}

static void rollback(const char* why) {
    Serial.printf("[OTA] going back to %s (fw %s): %s\n", _prevLabel.c_str(), _fromVer.c_str(), why);
    Preferences p; p.begin("ota", false);
    p.putBool("trial", false);
    p.putString("note", String(FW_VERSION) + " rolled back to " + _fromVer + ": " + why);
    p.putString("skip", FW_VERSION);     // do not install this same version again by itself
    p.putBool("enabled", false);         // 1.x reads this key: stops it from installing the same file in a loop
    p.putString("boot_ver", _fromVer);
    p.end();
    const esp_partition_t* prev = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, _prevLabel.c_str());
    if (prev && esp_ota_set_boot_partition(prev) == ESP_OK) { setPumpAllowed(false); delay(300); ESP.restart(); }
    Serial.println("[OTA] cannot select the previous firmware: staying on this one");
    _trial = false;
}

void otaInit() {
    Preferences p; p.begin("ota", false);
    String u = p.getString("url2", "");
    _url  = u.length() ? u : String(OTA_DEFAULT_URL);
    _note = p.getString("note", "");
    _trial = p.getBool("trial", false);
    _prevLabel = p.getString("prev", ""); _fromVer = p.getString("from", "");
    String bootVer = p.getString("boot_ver", "");
    const esp_partition_t* run = esp_ota_get_running_partition();
    String runLabel = run ? run->label : "";

    if (_trial && runLabel == _prevLabel) {              // the bootloader already went back
        _trial = false; p.putBool("trial", false);
        _note = "new firmware did not start; back on " + String(FW_VERSION); p.putString("note", _note);
    }
    if (!_trial && bootVer.length() && bootVer != FW_VERSION && esp_reset_reason() == ESP_RST_SW) {
        // Updated by a firmware that does not arm the trial (1.x): arm it now, the other slot is the way back.
        const esp_partition_t* other = esp_ota_get_next_update_partition(NULL);
        esp_app_desc_t desc;
        if (other && run && other != run && esp_ota_get_partition_description(other, &desc) == ESP_OK) {
            _trial = true; _prevLabel = other->label; _fromVer = bootVer;
            p.putBool("trial", true); p.putString("prev", _prevLabel); p.putString("from", _fromVer); p.putUChar("boots", 0);
        }
    }
    uint8_t boots = 0;
    if (_trial) { boots = p.getUChar("boots", 0) + 1; p.putUChar("boots", boots); }
    if (bootVer != FW_VERSION) p.putString("boot_ver", FW_VERSION);
    p.end();

    if (!_trial) { esp_ota_mark_app_valid_cancel_rollback(); }
    else {
        Serial.printf("[OTA] fw %s on trial (boot %u of %u), previous %s in %s\n", FW_VERSION, boots, OTA_MAX_BOOTS, _fromVer.c_str(), _prevLabel.c_str());
        if (boots > OTA_MAX_BOOTS) rollback("restarted too often before reaching the network");
    }
    Serial.printf("[OTA] fw %s, updates from %s\n", FW_VERSION, _url.c_str());
}

void otaNetworkProven() {
    if (!_trial) return;
    _trial = false;
    esp_ota_mark_app_valid_cancel_rollback();
    _note = String(FW_VERSION) + " installed over " + _fromVer;
    Preferences p; p.begin("ota", false); p.putBool("trial", false); p.putString("note", _note); p.end();
    evAdd("update", "update", _note);
}

// ---------------------------------------------------------------------------------------------
static bool httpText(const String& url, String& out, String& err) {
    esp_task_wdt_reset();
    WiFiClientSecure c; c.setInsecure(); c.setTimeout(12);
    HTTPClient h; h.setTimeout(12000); h.setReuse(false);
    h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (!h.begin(c, url)) { err = "bad address"; return false; }
    int code = h.GET();
    if (code != 200) { err = code > 0 ? "HTTP " + String(code) : "no connection (" + String(code) + ")"; h.end(); return false; }
    out = h.getString();
    h.end();
    return true;
}

static String flashFrom(const String& url, const String& md5, int expectSize) {
    WiFiClientSecure c; c.setInsecure(); c.setTimeout(15);
    HTTPClient h; h.setTimeout(15000); h.setReuse(false);
    h.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    if (!h.begin(c, url)) return "bad address";
    int code = h.GET();
    if (code != 200) { String e = "firmware.bin: HTTP " + String(code); h.end(); return e; }
    int len = h.getSize();
    if (len <= 0) { h.end(); return "firmware.bin: size not given"; }
    if (expectSize > 0 && len != expectSize) { h.end(); return "firmware.bin is " + String(len) + " bytes, version.txt says " + String(expectSize) + " (GitHub still serving the old file? try again in 5 min)"; }
    if (!Update.begin(len)) { h.end(); return String("no room: ") + Update.errorString(); }
    if (md5.length() == 32) Update.setMD5(md5.c_str());
    WiFiClient* s = h.getStreamPtr(); static uint8_t buf[2048]; int got = 0; uint32_t lastData = millis();
    while (got < len) {
        esp_task_wdt_reset();
        size_t av = s->available();
        if (av) {
            int r = s->readBytes(buf, min(av, sizeof(buf)));
            if (r > 0) { if (Update.write(buf, r) != (size_t)r) { Update.abort(); h.end(); return String("write: ") + Update.errorString(); } got += r; lastData = millis(); }
        } else if (!s->connected() || millis() - lastData > 20000) break;
        else delay(2);
    }
    h.end();
    if (got != len) { Update.abort(); return "download cut at " + String(got) + " of " + String(len) + " bytes"; }
    if (!Update.end()) return String("file check failed: ") + Update.errorString();     // MD5 mismatch lands here
    return "";
}

String otaCheck(bool install, bool* willInstall, bool byHand) {
    if (willInstall) *willInstall = false;
    _pendVer = "";
    if (WiFi.status() != WL_CONNECTED) return _status = "no WiFi";
    String bust = "?nc=" + String((uint32_t)esp_random());      // GitHub's CDN keeps files for 5 minutes
    String txt, err;
    if (!httpText(_url + "/version.txt" + bust, txt, err)) return _status = "check failed: " + err;
    otaNetworkProven();                                           // reached the internet: a trial firmware is good
    txt.replace("\r", "");
    String lines[3]; int n = 0, start = 0;
    while (n < 3 && start <= (int)txt.length()) {
        int nl = txt.indexOf('\n', start);
        lines[n] = nl < 0 ? txt.substring(start) : txt.substring(start, nl);
        lines[n].trim(); n++;
        if (nl < 0) break;
        start = nl + 1;
    }
    String ver = lines[0];
    if (ver.length() == 0 || ver.length() > 20 || !isDigit(ver[0])) return _status = "check failed: version.txt is not a version";
    if (tpCompareVersions(ver.c_str(), FW_VERSION) <= 0) return _status = "up to date (" FW_VERSION ", GitHub has " + ver + ")";
    Preferences p; p.begin("ota", true); String skip = p.getString("skip", ""); p.end();
    if (skip == ver && !byHand) return _status = ver + " was tried and rolled back: not installed again by itself";
    _pendVer = ver; _pendMd5 = lines[1].length() == 32 ? lines[1] : String(""); _pendSize = lines[2].toInt();
    if (willInstall) *willInstall = true;
    if (!install) return _status = ver + " available";
    otaInstallPending();
    return _status;
}

void otaInstallPending() {
    if (_pendVer.length() == 0) return;
    if (isPumpAllowed()) { _status = _pendVer + " available: waiting for the pump to stop"; return; }
    String ver = _pendVer; _pendVer = "";
    _status = "installing " + ver;
    evAdd("update", "update", "installing " + ver + " over " FW_VERSION);
    const esp_partition_t* run = esp_ota_get_running_partition();
    String err = flashFrom(_url + "/firmware.bin?nc=" + String((uint32_t)esp_random()), _pendMd5, _pendSize);
    if (err.length()) { _status = "update failed: " + err; evAdd("error", "update", ver + ": " + err); return; }
    Preferences p; p.begin("ota", false);
    p.putBool("trial", true); p.putUChar("boots", 0);
    p.putString("prev", run ? run->label : ""); p.putString("from", FW_VERSION);
    p.remove("skip");
    p.end();
    Serial.println("[OTA] installed, restarting on trial");
    delay(800);
    ESP.restart();
}

void otaProcess() {
    uint32_t now = uptimeS();
    if (_trial && now > OTA_TRIAL_S) { rollback("no network within 10 minutes"); return; }

    bool manual = _checkRequested.exchange(false);
    if (!manual && !(now >= _nextCheckS)) return;
    if (WiFi.status() != WL_CONNECTED) { if (!manual) _nextCheckS = now + 60; return; }
    _nextCheckS = now + OTA_CHECK_EVERY_S;
    bool newer = false;
    bool mayInstall = manual || cfg().otaAuto;
    otaCheck(false, &newer, manual);
    if (!newer || !mayInstall) return;
    if (isPumpAllowed()) {
        _status = _pendVer + " available: waiting for the pump to stop";
        _nextCheckS = now + OTA_RETRY_BUSY_S;
        return;
    }
    otaInstallPending();
}
