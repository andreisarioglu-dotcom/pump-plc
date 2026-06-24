#pragma once
#include <Arduino.h>

void   ntpInit();
bool   ntpIsSynced();
String ntpGetTimestamp();   // "YYYY-MM-DD HH:MM:SS" oppure "??:??:??" se non sincronizzato
