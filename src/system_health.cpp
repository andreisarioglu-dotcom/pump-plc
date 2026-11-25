#include "system_health.h"
#include "config.h"
#include "ntp_time.h"
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <string.h>

static SystemState _state = STATE_BOOTING;
static bool _wifiDown = false;
static bool _agbotParseError = false;

#define LOG_SIZE     24
#define LOG_LINE_LEN 132
static char _log[LOG_SIZE][LOG_LINE_LEN];
static int  _logHead = 0, _logCount = 0;
static char _activeError[128] = {0};

const char* systemStateToString(SystemState s) {
    switch (s) {
        case STATE_BOOTING: return "BOOT";
        case STATE_AUTO:    return "AUTO";
        case STATE_MANUAL:  return "MANUAL";
        default:            return "AUTO";
    }
}

void systemHealthInit() {
    esp_task_wdt_init(WDT_LOOP_TIMEOUT_S, true);
    esp_task_wdt_add(NULL);
    _state = STATE_BOOTING;
}
void systemHealthUpdate() { esp_task_wdt_reset(); }

SystemState getSystemState()              { return _state; }
void        setSystemState(SystemState s) { _state = s; }
void setWifiDown(bool down) { _wifiDown = down; }
bool isWifiDown()           { return _wifiDown; }
uint32_t uptimeS() { return (uint32_t)(esp_timer_get_time() / 1000000LL); }

void setAgbotParseError(bool val) { _agbotParseError = val; }
bool hasAgbotParseError()         { return _agbotParseError; }

void addLogEntry(const char* msg) {
    int idx = _logHead % LOG_SIZE;
    String ts = ntpGetTimestamp();
    snprintf(_log[idx], LOG_LINE_LEN, "%s  %s", ts.c_str(), msg);
    _logHead++;
    if (_logCount < LOG_SIZE) _logCount++;
    Serial.printf("[Log] %s\n", msg);
}
int getLogCount() { return _logCount; }
const char* getLogEntry(int i) {
    if (i < 0 || i >= _logCount) return nullptr;
    int idx = ((_logHead - 1 - i) % LOG_SIZE + LOG_SIZE) % LOG_SIZE;
    return _log[idx];
}

void setError(const char* msg) { strncpy(_activeError, msg, sizeof(_activeError) - 1); _activeError[sizeof(_activeError) - 1] = '\0'; }
void clearError()              { _activeError[0] = '\0'; }
const char* getActiveError()   { return _activeError[0] ? _activeError : nullptr; }
