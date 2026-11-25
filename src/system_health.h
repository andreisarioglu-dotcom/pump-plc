#pragma once
#include <Arduino.h>

// Mode of the controller. STALE_DATA and WIFI_RECONNECTING are no longer modes (2.0.0): a missing
// level email does not lock the pump any more, and "no WiFi" is a flag next to the mode, so a manual
// mode survives a WiFi drop. The two names stay only for the LED code.
enum SystemState { STATE_BOOTING, STATE_AUTO, STATE_MANUAL, STATE_STALE_DATA, STATE_WIFI_RECONNECTING };

const char* systemStateToString(SystemState s);

void systemHealthInit();          // hardware watchdog on the main loop
void systemHealthUpdate();        // every loop(): feeds the watchdog

SystemState getSystemState();
void        setSystemState(SystemState s);

void setWifiDown(bool down);
bool isWifiDown();

uint32_t uptimeS();               // seconds since boot (64-bit clock underneath: no 49-day wrap)

// a Gasbot email we could not read (yellow blinking LED until the next good one)
void setAgbotParseError(bool val);
bool hasAgbotParseError();

// last 24 lines for the controller's own page (newest first)
void        addLogEntry(const char* msg);
int         getLogCount();
const char* getLogEntry(int i);

void        setError(const char* msg);
void        clearError();
const char* getActiveError();
