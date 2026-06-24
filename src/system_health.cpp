#include "system_health.h"
#include "pump_controller.h"
#include "config.h"
#include <esp_task_wdt.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Stato
// ---------------------------------------------------------------------------
static SystemState _state         = STATE_BOOTING;
static uint32_t    _manualStartMs = 0;

// ---------------------------------------------------------------------------
// Dati AgBot
// ---------------------------------------------------------------------------
static bool    _hadFirstAgbot  = false;
static uint32_t _lastAgbotMs   = 0;
static char    _lastAgbotTs[24] = "Nessuno";

// ---------------------------------------------------------------------------
// Flag parse error AgBot
// ---------------------------------------------------------------------------
static bool _agbotParseError = false;

// ---------------------------------------------------------------------------
// Log circolare
// ---------------------------------------------------------------------------
#define LOG_SIZE     20
#define LOG_LINE_LEN 96

static char _log[LOG_SIZE][LOG_LINE_LEN];
static int  _logHead  = 0;
static int  _logCount = 0;

// ---------------------------------------------------------------------------
// Errore attivo
// ---------------------------------------------------------------------------
#define ERR_LEN 128
static char _activeError[ERR_LEN] = {0};

// ---------------------------------------------------------------------------
// Implementazione
// ---------------------------------------------------------------------------

const char* systemStateToString(SystemState s) {
    switch (s) {
        case STATE_BOOTING:           return "BOOT";
        case STATE_AUTO:              return "AUTO";
        case STATE_MANUAL:            return "MANUAL";
        case STATE_STALE_DATA:        return "STALE_DATA";
        case STATE_WIFI_RECONNECTING: return "WIFI_RECONNECTING";
        default:                      return "UNKNOWN";
    }
}

void systemHealthInit() {
    esp_task_wdt_init(WDT_LOOP_TIMEOUT_S, true);
    esp_task_wdt_add(NULL);
    _state = STATE_BOOTING;
}

void systemHealthUpdate() {
    // Reset watchdog hardware — se il loop si blocca per WDT_LOOP_TIMEOUT_S, il PLC si resetta.
    // Al riavvio, pumpControllerInit() garantisce pompa spenta prima di qualsiasi altra cosa.
    esp_task_wdt_reset();

    if (_state == STATE_BOOTING || _state == STATE_STALE_DATA) return;

    // Controllo STALE_DATA: nessun evento AgBot valido per STALE_DATA_TIMEOUT_MS
    if (_hadFirstAgbot) {
        uint32_t elapsed = millis() - _lastAgbotMs;
        if (elapsed > STALE_DATA_TIMEOUT_MS) {
            setError("Nessun evento AgBot per >24h — watchdog attivato");
            setSystemState(STATE_STALE_DATA);
            setPumpAllowed(false);  // fail-safe: pompa spenta
            addLogEntry("STALE_DATA: pompa forzata OFF, attesa riconnessione AgBot");
            return;
        }
    }

    // Timeout modalità MANUAL
    if (_state == STATE_MANUAL) {
        if (millis() - _manualStartMs > MANUAL_MODE_TIMEOUT_MS) {
            setSystemState(STATE_AUTO);
            addLogEntry("Timeout MANUAL (6h) — torna AUTO");
        }
    }
}

SystemState getSystemState()        { return _state; }
void        setSystemState(SystemState s) { _state = s; }

void enterManualMode() {
    _state = STATE_MANUAL;
    _manualStartMs = millis();
}

void recordAgbotEvent(const char* timestamp) {
    _lastAgbotMs  = millis();
    _hadFirstAgbot = true;
    strncpy(_lastAgbotTs, timestamp, sizeof(_lastAgbotTs) - 1);
    _lastAgbotTs[sizeof(_lastAgbotTs) - 1] = '\0';

    // Se eravamo in STALE_DATA, il nuovo evento valido riporta in AUTO
    if (_state == STATE_STALE_DATA) {
        clearError();
        setSystemState(STATE_AUTO);
        addLogEntry("AgBot ricevuto — uscita da STALE_DATA, torna AUTO");
    }
}

uint32_t getSecondsSinceAgbot() {
    if (!_hadFirstAgbot) return UINT32_MAX;
    return (millis() - _lastAgbotMs) / 1000;
}

String getLastAgbotTimestamp() { return String(_lastAgbotTs); }

void setAgbotParseError(bool val) { _agbotParseError = val; }
bool hasAgbotParseError()         { return _agbotParseError; }

void addLogEntry(const char* msg) {
    int idx = _logHead % LOG_SIZE;
    strncpy(_log[idx], msg, LOG_LINE_LEN - 1);
    _log[idx][LOG_LINE_LEN - 1] = '\0';
    _logHead++;
    if (_logCount < LOG_SIZE) _logCount++;
}

int getLogCount() { return _logCount; }

const char* getLogEntry(int i) {
    if (i < 0 || i >= _logCount) return nullptr;
    int idx = ((_logHead - 1 - i) % LOG_SIZE + LOG_SIZE) % LOG_SIZE;
    return _log[idx];
}

void setError(const char* msg) {
    strncpy(_activeError, msg, ERR_LEN - 1);
    _activeError[ERR_LEN - 1] = '\0';
}

void clearError()              { _activeError[0] = '\0'; }
const char* getActiveError()   { return _activeError[0] ? _activeError : nullptr; }
