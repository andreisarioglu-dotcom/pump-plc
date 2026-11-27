#pragma once
#include <Arduino.h>

// The one place that decides when the relay closes.
//
//   AUTO    the pump follows the tank level emails (fill: at or under LOW → ON, at or over HIGH → OFF)
//   MANUAL  somebody switched it (Zeus, the controller's page, an email); back to AUTO after manualH hours
//
// Safety that always holds, whatever switched the pump on: no run lasts longer than maxH hours.
// At power-on and after any restart the pump is OFF and stays OFF until a new order or level email.
enum CtlSrc { SRC_LEVEL, SRC_ZEUS, SRC_WEB, SRC_EMAIL, SRC_TIMER, SRC_SAFETY, SRC_SERIAL, SRC_UPDATE };

void ctlInit();
void ctlProcess();                       // every loop(): timer, run limit, manual timeout

// Each returns one line saying what was done (used for replies). who = the email address / "" .
String ctlOn(CtlSrc src, long minutes = 0, const String& who = "");
String ctlOff(CtlSrc src, long delayMinutes = 0, const String& who = "");
String ctlAuto(CtlSrc src, const String& who = "");

// A level read from a Gasbot email. ageS = how old the email is; ageKnown=false when the clock is not set.
// what: where the level came from, for the history ("email", "Agbot webhook")
void ctlLevel(int pct, uint32_t ageS, bool ageKnown, const char* what = "email");

int      ctlLevelPct();                  // -1 = none yet
uint32_t ctlLevelAgeS();                 // UINT32_MAX = none yet
uint32_t ctlRunS();                      // seconds the pump has been on (0 when off)
long     ctlTimerLeftS();                // -1 = no timer
bool     ctlWasRunningAtRestart();       // the pump was ON when the controller last restarted
String   ctlStatusText();                // several lines, for emails
