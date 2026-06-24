#include <Arduino.h>
#include <FastLED.h>
#include <LittleFS.h>
#include "pins.h"
#include "config.h"
#include "pump_controller.h"
#include "alarm_io.h"
#include "system_health.h"
#include "web_server.h"
#include "agbot_email_parser.h"
#include "manual_command_email.h"
#include "ntp_time.h"
#include <WiFi.h>

// ---------------------------------------------------------------------------
// Prototipi
// ---------------------------------------------------------------------------
static void wifiConnect();
static void onWifiEvent(WiFiEvent_t event);

// ---------------------------------------------------------------------------
// Stato WiFi
// ---------------------------------------------------------------------------
static bool     _wifiEverConnected = false;
static uint32_t _lastEmailCheck    = 0;
static uint32_t _lastCleanup       = 0;

// ---------------------------------------------------------------------------
// setup()
// ---------------------------------------------------------------------------
void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== PUMP-PLC avvio ===");

    // 1. LittleFS — usato da ESP Mail Client per cache timezone (tze.txt)
    if (!LittleFS.begin(true)) {
        Serial.println("[Boot] LittleFS mount fallito — tentativo format");
        LittleFS.format();
        LittleFS.begin(false);
    }
    {
        File f = LittleFS.open("/tze.txt", "w");
        if (f) { f.close(); Serial.println("[Boot] LittleFS OK"); }
        else    { Serial.println("[Boot] LittleFS write fallito"); }
    }

    // 2. Pompa spenta prima di tutto il resto (fail-safe hardware garantito
    //    dal contatto NO, ma questa chiamata imposta anche lo stato software)
    pumpControllerInit();

    // 3. Alarm IO (LED + buzzer)
    alarmIoInit();
    beepBoot();

    // 3. System health (watchdog software)
    systemHealthInit();

    // 4. WiFi
    WiFi.onEvent(onWifiEvent);
    wifiConnect();

    // 5. NTP (solo se già connesso; altrimenti si avvia nell'evento GOT_IP)
    if (WiFi.status() == WL_CONNECTED) {
        ntpInit();
    }

    // 6. Web server
    webServerInit();

    // Sistema pronto — entra in AUTO (pompa OFF, aspetta eventi AgBot)
    setSystemState(STATE_AUTO);
    addLogEntry("Sistema avviato");
    Serial.println("Boot completo. IP: " + WiFi.localIP().toString());
    Serial.println("Comandi Serial (test hardware): r1on / r1off / status");
}

// ---------------------------------------------------------------------------
// loop()
// ---------------------------------------------------------------------------
void loop() {
    // Watchdog software reset + controllo STALE_DATA + timeout MANUAL
    systemHealthUpdate();

    // LED e buzzer in base allo stato corrente
    alarmIoUpdate();

    // Comandi dalla dashboard web (flag settati dai callback async)
    webServerProcess();

    // Polling email (AgBot + comandi manuali)
    if (WiFi.status() == WL_CONNECTED) {
        if (millis() - _lastEmailCheck > EMAIL_POLL_INTERVAL_MS) {
            _lastEmailCheck = millis();
            agbotEmailCheck();
            manualCommandEmailCheck();
        }
        // Pulizia email vecchie (>30gg) — una volta ogni ora
        if (millis() - _lastCleanup > 60UL * 60UL * 1000UL) {
            _lastCleanup = millis();
            deleteOldEmails();
        }
    }

    // Comandi Serial per test hardware (utile durante commissioning)
    if (Serial.available()) {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        if (cmd == "r1on") {
            setPumpAllowed(true);
            Serial.println("Serial: pompa ON");
        } else if (cmd == "r1off") {
            setPumpAllowed(false);
            Serial.println("Serial: pompa OFF");
        } else if (cmd == "status") {
            Serial.printf("Pompa: %s | Stato: %s | Uptime: %lus\n",
                isPumpAllowed() ? "ON" : "OFF",
                systemStateToString(getSystemState()),
                millis() / 1000);
        } else if (cmd.length() > 0) {
            Serial.println("Comandi: r1on / r1off / status");
        }
    }

    delay(10);
}

// ---------------------------------------------------------------------------
// WiFi helpers
// ---------------------------------------------------------------------------
static void wifiConnect() {
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.print("Connessione WiFi");
    uint32_t t = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) {
        delay(500);
        Serial.print(".");
    }
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("\nWiFi timeout — sistema parte senza rete");
        setSystemState(STATE_WIFI_RECONNECTING);
    } else {
        Serial.println(" OK");
    }
}

static void onWifiEvent(WiFiEvent_t event) {
    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_GOT_IP:
            _wifiEverConnected = true;
            if (getSystemState() == STATE_WIFI_RECONNECTING) {
                setSystemState(STATE_AUTO);
                addLogEntry("WiFi riconnesso");
            }
            ntpInit();
            Serial.println("WiFi connesso: " + WiFi.localIP().toString());
            break;

        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
            if (_wifiEverConnected && getSystemState() != STATE_STALE_DATA) {
                setSystemState(STATE_WIFI_RECONNECTING);
                addLogEntry("WiFi disconnesso — riconnessione in corso");
            }
            WiFi.reconnect();
            break;

        default:
            break;
    }
}
