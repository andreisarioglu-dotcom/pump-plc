// Host-side tests for src/text_parse.cpp:  tools/host_tests/run.sh
#include "../../src/text_parse.h"
#include <cstdio>
#include <cstring>
#include <string>

static int fails = 0, total = 0;
#define EQ(got, want, what) do { total++; auto g = (got); auto w = (want); if (!(g == w)) { fails++; printf("FAIL %s\n", what); } } while (0)

static int level(const char* subject, const char* rawBody) {
    char buf[4096]; strncpy(buf, rawBody, sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
    tpDecodeQuotedPrintable(buf);
    return tpLevelPercent(subject, buf);
}
static TpCmd cmd(const char* s, long* mins = nullptr) { TpCommand c = tpParseCommand(s); if (mins) *mins = c.minutes; return c.cmd; }

int main() {
    // --- the three real Gasbot emails of September 2026 (the tank NAME holds "70% = OF") ---------
    EQ(level("Agbot Notification", "Hi,\r\n\r\nAgbot Liquid Monitor: Maitland AB machinery shed 70% = OF on 2nd Tank fill level has crossed 60% threshold and is now 58%\r\n\r\nAgbot Team\r\n"), 58, "19 Sept: 58%");
    EQ(level("Agbot Notification", "Hi,\r\n\r\nAgbot Liquid Monitor: Maitland AB machinery shed 70% = OF on 2nd Tank fill level has crossed 71% threshold and is now 72%\r\n\r\nAgbot Team\r\n"), 72, "13 Sept: 72%");
    EQ(level("Agbot Notification", "Hi,\r\n\r\nAgbot Liquid Monitor: Maitland AB machinery shed 70% = OF on 2nd Tank fill level has crossed 71% threshold and is now 73%\r\n\r\nAgbot Team\r\n"), 73, "12 Sept: 73%");
    // same email as Gmail stores it: quoted-printable, "=" written =3D, long line cut by soft breaks
    EQ(level("Agbot Notification", "Hi,\r\n\r\nAgbot Liquid Monitor: Maitland AB machinery shed 70% =3D OF on 2nd Tank f=\r\nill level has crossed 60% threshold and is now 5=\r\n8%\r\n\r\nAgbot Team\r\n"), 58, "quoted-printable, number cut in two");
    // multipart: plain part then the HTML part
    EQ(level("Agbot Notification", "--b1\r\nContent-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\nHi,\r\n\r\nAgbot Liquid Monitor: Maitland AB machinery shed 70% =3D OF on 2nd Tank fill level has crossed 60% threshold and is now 58%\r\n\r\n--b1\r\nContent-Type: text/html\r\n\r\n<p>Agbot Liquid Monitor: Maitland AB machinery shed 70% = OF on 2nd Tank fill level has crossed 60% threshold and is now <b>58%</b></p>\r\n--b1--\r\n"), 58, "multipart plain + html");
    EQ(level("Agbot Notification", "Agbot Liquid Monitor: Maitland C Shed fill level has crossed 87% threshold and is now 88%"), 88, "July format");
    EQ(level("Agbot Notification", "fill level has crossed 60% threshold and is now 59.6 %"), 60, "decimal rounds");
    EQ(level("Agbot Notification", "IS NOW 100%"), 100, "100%");
    EQ(level("Agbot Notification", "Your Agbot battery is low. Maitland AB machinery shed 70% = OF on 2nd Tank"), -1, "another Gasbot email: the 70% of the tank name is NOT a level");
    EQ(level("Agbot Notification", "Hi, welcome to Gasbot"), -1, "no percentage");
    EQ(level("Tank level: 65%", ""), 65, "unknown wording that speaks of a level: last percentage");
    EQ(level("", "shed 70% = OF tank level 41%"), 41, "fallback takes the last percentage, not the tank name's");

    // --- commands ----------------------------------------------------------------------------
    long m = 0;
    EQ(cmd("on"), TP_ON, "on");
    EQ(cmd("ON"), TP_ON, "ON");
    EQ(cmd(" Off "), TP_OFF, "Off with spaces");
    EQ(cmd("auto"), TP_AUTO, "auto");
    EQ(cmd("Status"), TP_STATUS, "status");
    EQ(cmd("on10", &m), TP_ON, "on10"); EQ(m, 10L, "on10 minutes");
    EQ(cmd("On 45", &m), TP_ON, "on 45"); EQ(m, 45L, "on 45 minutes");
    EQ(cmd("off in 30 min", &m), TP_OFF, "off in 30 min"); EQ(m, 30L, "off in 30 minutes");
    EQ(cmd("Please turn the pump ON", &m), TP_ON, "please turn the pump on"); EQ(m, 0L, "no timer");
    EQ(cmd("Re: Fwd: on"), TP_ON, "re fwd on");
    EQ(cmd("R: off"), TP_OFF, "Italian Outlook reply prefix");
    EQ(cmd("Pump on."), TP_ON, "punctuation");
    EQ(cmd("start"), TP_ON, "start");
    EQ(cmd("stop"), TP_OFF, "stop");
    EQ(cmd("accendi pompa per 20 minuti", &m), TP_ON, "italian on"); EQ(m, 20L, "italian timer");
    EQ(cmd("spegni"), TP_OFF, "italian off");
    EQ(cmd("on 5000"), TP_BAD_TIMER, "timer over 24 h");
    EQ(cmd("on 0"), TP_BAD_TIMER, "timer 0");
    EQ(cmd("Re: PUMP-PLC: pump ON"), TP_STATUS, "reply to our own notification never switches the pump");
    EQ(cmd("PUMP-PLC online: http://192.168.1.84"), TP_STATUS, "our own notification is never an ON");
    EQ(cmd("50% off everything on sale"), TP_NONE, "spam is not a command");
    EQ(cmd("Security alert"), TP_NONE, "google alert");
    EQ(cmd("Onboarding"), TP_NONE, "word starting with on");
    EQ(cmd(""), TP_NONE, "empty");
    EQ(cmd("shed pump on"), TP_ON, "one foreign word is fine");
    EQ(cmd("=?UTF-8?Q?On_=F0=9F=91=8D?="), TP_ON, "subject encoded by the phone (emoji)");
    EQ(cmd("=?UTF-8?B?T2Zm?="), TP_OFF, "base64 subject");

    // --- senders -----------------------------------------------------------------------------
    EQ(tpAddress("Andrei Sarioglu <Andrei.S@Gmail.com>"), std::string("andrei.s@gmail.com"), "address in brackets");
    EQ(tpAddress("jim@farm.com.au"), std::string("jim@farm.com.au"), "bare address");
    EQ(tpAddress("\"x@evil.com\" <real@farm.com>"), std::string("real@farm.com"), "display name with an address: the bracket one counts");
    EQ(tpAddress("no address"), std::string(""), "none");
    EQ(tpSenderAllowed("jim@farm.com.au", "andrei@x.com, Jim@Farm.com.au"), true, "in the list, case ignored");
    EQ(tpSenderAllowed("jim@farm.com.au", "andrei@x.com;liza@x.com"), false, "not in the list");
    EQ(tpSenderAllowed("jim@farm.com.au", "@farm.com.au"), true, "whole domain");
    EQ(tpSenderAllowed("jim@notfarm.com.au", "@farm.com.au"), false, "domain must match from the @");
    EQ(tpSenderAllowed("jim@farm.com.au", ""), false, "empty list allows nobody");
    EQ(tpSenderAllowed("", "@farm.com.au"), false, "no address");
    EQ(tpHeader("Subject: Re: on\r\nFrom: Jim\r\n <jim@farm.com.au>\r\n\r\n", "From"), std::string("Jim <jim@farm.com.au>"), "folded From header");
    EQ(tpHeader("From: a@b.c\r\nSubject: off 10\r\n", "subject"), std::string("off 10"), "subject, any case");
    EQ(tpHeader("From: a@b.c\r\n", "Subject"), std::string(""), "missing header");

    // --- dates and versions ------------------------------------------------------------------
    time_t t = 0;
    EQ(tpInternalDate("* 12 FETCH (UID 345 INTERNALDATE \"25-Nov-2026 08:12:33 +0000\" BODY[HEADER.FIELDS (SUBJECT FROM)] {85}", &t), true, "internaldate found");
    EQ((long long)t, 1795594353LL, "25 Nov 2026 08:12:33 UTC");
    EQ(tpInternalDate("INTERNALDATE \" 5-Jan-2027 00:00:00 +1030\"", &t), true, "day with a leading space, Adelaide summer offset");
    EQ((long long)t, 1799069400LL, "4 Jan 2027 13:30:00 UTC");
    EQ(tpInternalDate("* 1 FETCH (UID 2)", &t), false, "no date");
    EQ(tpCompareVersions("2.0.0", "1.0.2") > 0, true, "2.0.0 > 1.0.2");
    EQ(tpCompareVersions("1.0.1", "1.0.2") < 0, true, "1.0.1 < 1.0.2: never downgrade");
    EQ(tpCompareVersions("1.10.0", "1.9.9") > 0, true, "1.10 > 1.9 (numbers, not text)");
    EQ(tpCompareVersions("v2.0.0\n", "2.0.0") == 0, true, "same");
    EQ(tpCompareVersions("2.0", "2.0.0") == 0, true, "missing part is 0");

    printf("%d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
