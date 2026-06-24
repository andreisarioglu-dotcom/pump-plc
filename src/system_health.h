#pragma once
#include <Arduino.h>

// Stati del sistema
enum SystemState {
    STATE_BOOTING,
    STATE_AUTO,
    STATE_MANUAL,
    STATE_STALE_DATA,
    STATE_WIFI_RECONNECTING
};

const char* systemStateToString(SystemState s);

// Init e loop
void systemHealthInit();
void systemHealthUpdate();  // chiama ogni loop(): reset wdt, check STALE_DATA, check MANUAL timeout

// Stato
SystemState getSystemState();
void        setSystemState(SystemState s);
void        enterManualMode();   // imposta STATE_MANUAL e registra il timestamp di inizio

// Dati AgBot
void     recordAgbotEvent(const char* timestamp);
uint32_t getSecondsSinceAgbot();
String   getLastAgbotTimestamp();

// Flag errore parser AgBot (overlay su AUTO — non è uno stato separato)
void setAgbotParseError(bool val);
bool hasAgbotParseError();

// Log circolare (ultimi 20 eventi in RAM)
void        addLogEntry(const char* msg);
int         getLogCount();
const char* getLogEntry(int i);   // i=0 = evento più recente

// Errore attivo
void        setError(const char* msg);
void        clearError();
const char* getActiveError();     // nullptr se nessun errore
