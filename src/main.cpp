// PUMP-PLC 2.0.0 — tank pump controller (Waveshare ESP32-S3-Relay-6CH)
//
//   level emails (Gasbot) ─┐
//   Zeus (commands, settings, report) ─┼─► control.cpp ─► relay CH1 + CH2
//   own page / email commands ─┘
//
// The pump is OFF at power-on and after every restart, and no run lasts longer than the run limit.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_system.h>
#include "pins.h"
#include "config.h"
#include "pump_controller.h"
#include "alarm_io.h"
#include "system_health.h"
#include "store.h"
#include "events.h"
#include "control.h"
#include "mailbox.h"
#include "zeus_link.h"
#include "web_server.h"
#include "ntp_time.h"
#include "wifi_manager.h"
#include "ota_update.h"

static bool _wifiEverConnected = false;
static bool _netReady = false;           // web server + clock started
static bool _ipMailSent = false;
static volatile bool _gotIp = false;
static uint32_t _wifiDownSinceS = 0;

static void onWifiEvent(WiFiEvent_t event) {
    if (wifiManagerIsAPMode()) return;
    if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) { _gotIp = true; }
    else if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) { setWifiDown(true); WiFi.reconnect(); }
}

static const char* resetWhy() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power on"; case ESP_RST_SW: return "restart"; case ESP_RST_PANIC: return "crash";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog (the program hung)";
        case ESP_RST_BROWNOUT: return "low voltage"; default: return "reset";
    }
}

void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== PUMP-PLC " FW_VERSION " ===");

    pumpControllerInit();            // relays released before anything else
    alarmIoInit();
    beepBoot();
    systemHealthInit();
    storeInit();
    ctlInit();
    mailInit();
    otaInit();                       // may go back to the previous firmware right here

    evAdd("boot", "restart", String("started, firmware " FW_VERSION ", ") + resetWhy() +
          (ctlWasRunningAtRestart() ? ". The pump was ON before: it is OFF now" : ""), 0);

    WiFi.onEvent(onWifiEvent);
    if (!wifiManagerConnect()) {
        setWifiDown(true);
        wifiManagerStartAP();
        addLogEntry("No WiFi: setup network PUMP-PLC-SETUP is up");
    }
    setSystemState(STATE_AUTO);
}

static void startNetworkServices() {
    if (_netReady) return;
    _netReady = true;
    ntpInit();
    webServerInit();
    Serial.println("Ready: http://" + WiFi.localIP().toString());
}

void loop() {
    systemHealthUpdate();
    alarmIoUpdate();
    ctlProcess();                    // timers and the run limit work with or without network
    otaProcess();                    // trial timeout must run in setup-network mode too

    if (wifiManagerIsAPMode()) { wifiManagerProcess(); delay(10); return; }

    bool up = WiFi.status() == WL_CONNECTED;
    if (up && (_gotIp || !_netReady)) {
        _gotIp = false;
        if (isWifiDown() && _wifiEverConnected) evAdd("error", "restart", "WiFi was down for " + String((uptimeS() - _wifiDownSinceS) / 60) + " min");
        setWifiDown(false); _wifiEverConnected = true;
        ledFlashWifiOk();
        startNetworkServices();
        zeusPollSoon();
    }
    if (!up) {
        if (!isWifiDown() || _wifiDownSinceS == 0) _wifiDownSinceS = uptimeS();
        setWifiDown(true);
    }
    if (_netReady) webServerProcess();

    if (up) {
        // the address of the page, once per start (1.x sent it at every WiFi reconnection)
        if (!_ipMailSent && ntpIsSynced() && cfg().notify.length()) {
            _ipMailSent = true;
            mailQueue(cfg().notify, "PUMP-PLC online: http://" + WiFi.localIP().toString(),
                      String("The pump controller started (") + resetWhy() + ").\n\n" + ctlStatusText());
        }
        zeusLinkProcess();
        mailProcess();
    }

    if (Serial.available()) {
        String cmd = Serial.readStringUntil('\n'); cmd.trim();
        if (cmd == "r1on") Serial.println(ctlOn(SRC_SERIAL));
        else if (cmd == "r1off") Serial.println(ctlOff(SRC_SERIAL));
        else if (cmd == "auto") Serial.println(ctlAuto(SRC_SERIAL));
        else if (cmd == "status") { Serial.println(ctlStatusText()); Serial.println("Zeus: " + zeusLinkStatus() + "\nMailbox: " + mailStatus() + "\nUpdate: " + otaGetStatus()); }
        else if (cmd.startsWith("level ")) ctlLevel(cmd.substring(6).toInt(), 0, true);     // bench test: level 58
        else if (cmd.startsWith("link ")) Serial.println(zeusSetLink(cmd.substring(5)) ? "link saved" : "not a link code");
        else if (cmd.length()) Serial.println("Commands: r1on · r1off · auto · status · level <pct> · link <code>");
    }
    delay(10);
}
