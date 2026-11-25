#pragma once
#include <Arduino.h>

// What happened, kept for Zeus (pump_events) and for the page of the controller itself.
// kind:   pump_on · pump_off · level · boot · mode · command · email · update · error · settings
// source: level · zeus · web · email · timer · safety · restart · update · serial
// Events wait in memory (48) until Zeus confirms them; with no link to Zeus the oldest are dropped.
void evAdd(const char* kind, const char* source, const String& detail, int pumpOn = -1, int levelPct = -1);

int      evPending();
// JSON array of up to `max` waiting events, oldest first, at most ~maxBytes long.
String   evJson(int max, size_t maxBytes);
void     evAck(uint32_t seq);      // Zeus stored everything up to this sequence
