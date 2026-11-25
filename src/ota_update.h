#pragma once
#include <Arduino.h>

// Firmware updates pulled from GitHub over HTTPS (no open port, works from any network).
//
//   <url>/version.txt    line 1: version ("2.0.1")   line 2: MD5 of firmware.bin   line 3: its size in bytes
//   <url>/firmware.bin   the PUBLIC build (env "ota": no password inside, see public_build.h)
//
// What changed from 1.x, where the update never arrived:
//   - on by default, with the GitHub address built in (1.x: off and empty until typed on the page)
//   - installs only a HIGHER version (1.x installed anything different: it would have downgraded)
//   - the download is checked (size + MD5) before it is accepted
//   - a new firmware runs on trial: if it does not get back on the network within 10 minutes, or
//     restarts 4 times, the controller goes back to the previous firmware by itself
//   - never while the pump is running
void otaInit();                 // setup(), before WiFi: trial bookkeeping
void otaProcess();              // every loop(); returns quickly unless a check is due

void   otaRequestCheck();       // check at the next pass (page of the controller)
// Checks now (blocking, a few seconds). install=false only looks. *willInstall = a newer version is there.
// byHand = a person asked: a version that was rolled back before may be tried again.
String otaCheck(bool install, bool* willInstall = nullptr, bool byHand = false);
void   otaInstallPending();     // after otaCheck(false) found one: install it now (reboots on success)

void   otaNetworkProven();      // somebody reached the internet (Zeus poll): a firmware on trial is kept

String otaGetStatus();
String otaGetUrl();
bool   otaSetUrl(const String& url);   // "" = back to the built-in GitHub address
bool   otaOnTrial();
String otaNote();               // last update story ("2.0.1 installed over 2.0.0", "2.0.1 rolled back: …")
