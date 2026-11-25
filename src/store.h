#pragma once
#include <Arduino.h>

// Everything the controller remembers (NVS): how the pump follows the level, who may command it by
// email, the mailbox and dashboard logins, the link to Zeus. Old keys of firmware 1.x are read as they
// are, so an update keeps the thresholds and the admin address.
struct Settings {
    bool   drain     = false;   // false = fill (low level → pump ON), true = drain (high level → pump ON)
    int    low       = 60;
    int    high      = 71;
    int    maxH      = 4;       // no run lasts longer than this
    int    manualH   = 6;       // manual mode goes back to automatic after this
    String notify;              // where notifications go ("" = none)
    bool   emailCmd  = true;    // accept commands by email
    String senders;             // extra addresses allowed to send them (notify is always allowed)
    String levelFrom = "gasbot.io";
    bool   otaAuto   = true;
    int    rev       = 0;       // settings revision last taken from Zeus (0 = never)
};

void            storeInit();
const Settings& cfg();
bool            cfgValid(const Settings& s, String* why = nullptr);
bool            cfgSave(const Settings& s, String* why = nullptr);

String credEmail();
String credEmailPass();
bool   credSetEmail(const String& addr, const String& pass);   // empty pass = keep the stored one
String credWebUser();
String credWebPass();
bool   credSetWebPass(const String& pass);
bool   credWebPassIsDefault();

String zeusUrl();
String zeusAnon();
String zeusToken();
bool   zeusSetLink(const String& code);   // "https://x.supabase.co#anon#token"; "" unlinks
