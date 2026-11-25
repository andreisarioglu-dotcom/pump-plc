#pragma once
// Pure text parsing: no Arduino, no network. Compiled on the Mac too (tools/host_tests/run.sh),
// so every email format we have seen stays covered by a test.
#include <string>
#include <time.h>

// Quoted-printable in place: soft line breaks ("=\r\n") and =XX.
void tpDecodeQuotedPrintable(char* s);

// Tank level from a Gasbot email. The real text carries THREE percentages:
//   "Agbot Liquid Monitor: Maitland AB machinery shed 70% = OF on 2nd Tank fill level has crossed
//    60% threshold and is now 58%"
// (the tank's own name has one). Only "is now NN%" is the level. -1 when there is none.
int tpLevelPercent(const char* subject, const char* body);

enum TpCmd { TP_NONE = 0, TP_ON, TP_OFF, TP_AUTO, TP_STATUS, TP_BAD_TIMER };
struct TpCommand {
    TpCmd       cmd = TP_NONE;
    long        minutes = 0;      // 0 = no timer, else 1..1440
    std::string clean;            // subject as understood (for logs and replies)
    bool        replyToUs = false; // a reply to one of our own notifications: never switches the pump
};
// Email subject → command. Tolerates Re:/Fwd:, punctuation, filler words ("Please turn the pump ON"),
// "on 10" / "on10" / "off in 30 min".
TpCommand tpParseCommand(const std::string& subject);

// "Andrei <A.B@Gmail.com>" → "a.b@gmail.com". Empty when there is no address.
std::string tpAddress(const std::string& fromHeader);

// list: addresses or "@domain" entries separated by comma, semicolon or space. Case-insensitive.
bool tpSenderAllowed(const std::string& addr, const std::string& list);

// Value of a header in a raw header block (unfolded, trimmed). Empty when missing.
std::string tpHeader(const char* block, const char* name);

// =?UTF-8?Q?...?= and =?UTF-8?B?...?= in a subject (phones encode a subject with an accent or emoji).
std::string tpDecodeMimeWords(const std::string& s);

// Finds INTERNALDATE "25-Nov-2026 08:12:33 +1030" in an IMAP FETCH line. UTC seconds in *out.
bool tpInternalDate(const char* line, time_t* out);

// "2.0.0" vs "1.10.3": <0, 0, >0. Missing parts count as 0; anything after the numbers is ignored.
int tpCompareVersions(const char* a, const char* b);
