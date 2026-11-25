#pragma once
#include <Arduino.h>

// Link to Zeus (Supabase): every ZEUS_POLL_S seconds one HTTPS call, pump_poll, carries the status and
// the events up and brings settings and commands down. Commands are answered with pump_done.
// Not linked (no code typed on the controller's page) = this module does nothing and the controller
// works on its own from the level emails, as before.
void zeusLinkProcess();       // every loop()
bool zeusLinked();
String zeusLinkStatus();      // "ok 8 s ago" · "HTTP 401: unknown token" · "not linked"
String zeusStatusJson();      // the status object sent to Zeus (also shown on the controller's page)
void zeusPollSoon();          // something changed: report within a second or two
