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
#include "wifi_manager.h"
#include "ota_update.h"
#include <WiFi.h>

// ---------------------------------------------------------------------------
// Prototipi
// ---------------------------------------------------------------------------
static void onWifiEvent(WiFiEvent_t event);

// ---------------------------------------------------------------------------
// Stato WiFi
// ---------------------------------------------------------------------------
static bool     _wifiEverConnected = false;
static uint32_t _lastEmailCheck    = 0;
static uint32_t _lastCleanup       = 0;
// Alterna AgBot e manual command check: mai due sessioni IMAP back-to-back.
// Ogni sessione può durare fino a 25s; due consecutive sfiorerebbero il WDT (30s).
static bool     _emailPhaseAgbot   = true;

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

    // 3b. AgBot parser (soglie NVS + warning placeholder domain)
    agbotParserInit();

    // 3c. Mittente autorizzato comandi email (NVS, default EMAIL_OWNER)
    manualCommandEmailInit();

    // 4. WiFi — STA con credenziali NVS/config.h; se fallisce (rete non
    //    trovata o password sbagliata) → AP di provisioning con captive portal
    WiFi.onEvent(onWifiEvent);
    if (!wifiManagerConnect()) {
        setSystemState(STATE_WIFI_RECONNECTING);   // LED viola lampeggiante
        wifiManagerStartAP();
        addLogEntry("WiFi failed - AP provisioning active");
        Serial.println("Boot in AP provisioning. Pompa OFF, web server principale non avviato.");
        Serial.println("Comandi Serial (test hardware): r1on / r1off / status");
        return;   // il resto dell'init richiede la rete; loop() gestisce il portal
    }

    // 5. NTP (solo se già connesso; altrimenti si avvia nell'evento GOT_IP)
    if (WiFi.status() == WL_CONNECTED) {
        ntpInit();
    }

    // 6. Web server
    webServerInit();

    // 7. OTA remoto (pull HTTPS — impostazioni NVS/dashboard)
    otaInit();

    // Sistema pronto — entra in AUTO (pompa OFF, aspetta eventi AgBot)
    setSystemState(STATE_AUTO);
    addLogEntry("System started");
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

    // AP provisioning: DNS captive portal + reboot differito + retry STA.
    // In questa modalità il web server principale non è avviato: solo il
    // portal, il watchdog e i comandi Serial restano attivi. Pompa OFF.
    if (wifiManagerIsAPMode()) {
        wifiManagerProcess();
    } else {
        // Comandi dalla dashboard web (flag settati dai callback async)
        webServerProcess();
        // OTA remoto: check periodico + richieste manuali dalla dashboard
        otaProcess();
    }

    // Polling email — AgBot e manual command alternati ogni EMAIL_POLL_INTERVAL_MS.
    // Una sola sessione IMAP per ciclo: evita di avvicinare il WDT hardware (30s).
    // Escluso in AP provisioning (nessun init completo del sistema).
    if (!wifiManagerIsAPMode() && WiFi.status() == WL_CONNECTED) {
        if (millis() - _lastEmailCheck > EMAIL_POLL_INTERVAL_MS) {
            _lastEmailCheck = millis();
            if (_emailPhaseAgbot) {
                agbotEmailCheck();
            } else {
                manualCommandEmailCheck();
            }
            _emailPhaseAgbot = !_emailPhaseAgbot;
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
        } else if (cmd.startsWith("agbot_test ")) {
#ifdef DEBUG_AGBOT
            agbotTestInject(cmd.substring(11));
#else
            Serial.println("DEBUG_AGBOT non definito — aggiungilo in config.h per abilitare");
#endif
        } else if (cmd.length() > 0) {
            Serial.println("Comandi: r1on / r1off / status / agbot_test <pct|bad>");
        }
    }

    delay(10);
}

// ---------------------------------------------------------------------------
// WiFi helpers
// ---------------------------------------------------------------------------
static void onWifiEvent(WiFiEvent_t event) {
    // In AP provisioning gli eventi STA (disconnect da retry con password
    // errata, scan, ecc.) non devono toccare lo stato sistema né riconnettere:
    // se ne occupa wifiManagerProcess().
    if (wifiManagerIsAPMode()) return;

    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_GOT_IP:
            _wifiEverConnected = true;
            if (getSystemState() == STATE_WIFI_RECONNECTING) {
                setSystemState(STATE_AUTO);
                addLogEntry("WiFi reconnected");
            }
            ledFlashWifiOk();   // ciano fisso 2s: connessione riuscita
            ntpInit();
            Serial.println("WiFi connesso: " + WiFi.localIP().toString());
            break;

        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
            if (_wifiEverConnected && getSystemState() != STATE_STALE_DATA) {
                setSystemState(STATE_WIFI_RECONNECTING);
                addLogEntry("WiFi disconnected - reconnecting");
            }
            WiFi.reconnect();
            break;

        default:
            break;
    }
}
