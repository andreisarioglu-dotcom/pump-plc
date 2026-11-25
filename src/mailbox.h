#pragma once
#include <Arduino.h>

// The controller's mailbox (Gmail over IMAP + SMTP).
//
// One session a minute does both jobs:
//   1. level emails from Gasbot  → ctlLevel(); the email is then archived so it is read once
//   2. command emails            → on / off / auto / status, only from the allowed senders, only when
//                                   younger than 30 minutes; answered by email, then archived
// Any other email in the inbox is left alone (1.x answered and archived everything it found).
// Nothing happens until the mailbox login is set (page of the controller) and the clock is set (NTP):
// without a clock the age of an email is unknown.

void mailInit();

// Queue an email (sent from the loop, one per pass, never from a callback).
void mailQueue(const String& to, const String& subject, const String& body);

// Every loop(). Returns true when it used the network this pass (so the caller skips other long jobs).
bool mailProcess();

void   mailPollNow();          // read the mailbox at the next pass
bool   mailConfigured();
String mailStatus();           // "ok 40 s ago" · "login refused" · "not set up" …
uint32_t mailLastOkAgeS();     // UINT32_MAX = never
