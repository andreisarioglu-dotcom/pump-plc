#include "text_parse.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ---------------------------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------------------------
static std::string lower(const std::string& s) {
    std::string r = s;
    for (auto& c : r) c = (char)tolower((unsigned char)c);
    return r;
}
static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) a++;
    while (b > a && isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}
static const char* stristr(const char* hay, const char* needle) {
    if (!hay || !needle || !*needle) return nullptr;
    size_t n = strlen(needle);
    for (const char* p = hay; *p; p++)
        if (strncasecmp(p, needle, n) == 0) return p;
    return nullptr;
}

// ---------------------------------------------------------------------------------------------
// quoted-printable
// ---------------------------------------------------------------------------------------------
void tpDecodeQuotedPrintable(char* s) {
    char* r = s; char* w = s;
    while (*r) {
        if (*r == '=') {
            if (r[1] == '\r' && r[2] == '\n') { r += 3; continue; }
            if (r[1] == '\n') { r += 2; continue; }
            if (isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {
                char hex[3] = { r[1], r[2], 0 };
                *w++ = (char)strtol(hex, nullptr, 16);
                r += 3; continue;
            }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

// ---------------------------------------------------------------------------------------------
// tank level
// ---------------------------------------------------------------------------------------------
// First "NN%" (0..100) within maxChars of text. HTML tags and &nbsp; between the words are skipped
// by the caller's window being generous; a tag never contains a digit followed by '%'.
static int firstPctWithin(const char* text, int maxChars) {
    const char* p = text; const char* end = text + maxChars;
    while (*p && p < end) {
        if (isdigit((unsigned char)*p)) {
            double val = 0;
            while (isdigit((unsigned char)*p)) { val = val * 10 + (*p - '0'); p++; }
            if (*p == '.' && isdigit((unsigned char)p[1])) {
                p++; double div = 10;
                while (isdigit((unsigned char)*p)) { val += (*p - '0') / div; div *= 10; p++; }
            }
            const char* after = p;
            while (*p == ' ') p++;
            if (*p == '%') { int pct = (int)(val + 0.5); if (pct >= 0 && pct <= 100) return pct; }
            p = after; continue;
        }
        p++;
    }
    return -1;
}
// Last "is now NN%" in the text (last, in case several notifications are quoted in one email).
static int anchoredPct(const char* text) {
    if (!text) return -1;
    int result = -1; const char* p = text;
    while ((p = stristr(p, "is now")) != nullptr) {
        p += 6;
        int pct = firstPctWithin(p, 60);
        if (pct != -1) result = pct;
    }
    return result;
}
static int lastPct(const char* text) {
    if (!text) return -1;
    int result = -1; const char* p = text;
    while (*p) {
        int pct = firstPctWithin(p, 1 << 20);
        if (pct == -1) break;
        result = pct;
        // move past this percentage
        while (*p && *p != '%') p++;
        if (*p) p++;
    }
    return result;
}
int tpLevelPercent(const char* subject, const char* body) {
    int pct = anchoredPct(body);
    if (pct != -1) return pct;
    pct = anchoredPct(subject);
    if (pct != -1) return pct;
    // Unknown wording. The tank name itself may hold a percentage ("shed 70% = OF"), so the LAST one
    // is the only safe guess, and only from a text that speaks of a level at all.
    if (body && (stristr(body, "level") || stristr(body, "threshold"))) { pct = lastPct(body); if (pct != -1) return pct; }
    if (subject && (stristr(subject, "level") || stristr(subject, "threshold"))) return lastPct(subject);
    return -1;
}

// ---------------------------------------------------------------------------------------------
// commands
// ---------------------------------------------------------------------------------------------
static bool isFiller(const std::string& t) {
    static const char* words[] = {
        "the","a","an","please","pls","pump","pompa","turn","switch","set","mode","to","for","in","at",
        "min","mins","minute","minutes","minuti","now","plc","hi","hello","command","cmd","and","water",
        "per","la","il","tra","fra", nullptr };
    for (int i = 0; words[i]; i++) if (t == words[i]) return true;
    return false;
}
static bool isNumber(const std::string& t) {
    if (t.empty() || t.size() > 5) return false;
    for (char c : t) if (!isdigit((unsigned char)c)) return false;
    return true;
}

TpCommand tpParseCommand(const std::string& rawSubject) {
    TpCommand out;
    std::string sub = trim(lower(tpDecodeMimeWords(rawSubject)));

    // reply / forward prefixes, also repeated ("Re: Fwd: on"), also the Italian Outlook ones
    for (bool stripped = true; stripped; ) {
        stripped = false;
        static const char* prefixes[] = { "re:", "fwd:", "fw:", "r:", "i:", "reply:", "aw:", "sv:", nullptr };
        for (int i = 0; prefixes[i]; i++) {
            size_t n = strlen(prefixes[i]);
            if (sub.compare(0, n, prefixes[i]) == 0) { sub = trim(sub.substr(n)); stripped = true; break; }
        }
    }
    out.replyToUs = sub.find("pump-plc") != std::string::npos;

    std::string clean;
    for (char c : sub) clean += isalnum((unsigned char)c) ? c : ' ';
    out.clean = trim(clean);

    std::string tok[14]; int n = 0;
    {
        size_t i = 0;
        while (i < clean.size() && n < 14) {
            while (i < clean.size() && clean[i] == ' ') i++;
            size_t s = i;
            while (i < clean.size() && clean[i] != ' ') i++;
            if (i > s) tok[n++] = clean.substr(s, i - s);
        }
    }

    TpCmd cmd = TP_NONE; int cmdTok = -1; int unknown = 0; long mins = 0;
    for (int i = 0; i < n; i++) {
        const std::string& t = tok[i];
        if (isFiller(t) || isNumber(t)) continue;
        TpCmd c = TP_NONE; long m = 0;
        if (t == "auto" || t == "automatic" || t == "automatico" || t == "resume") c = TP_AUTO;
        else if (t == "status" || t == "state" || t == "stato" || t == "info" || t == "report" || t == "check") c = TP_STATUS;
        else if (t == "on" || t == "start" || t == "accendi") c = TP_ON;
        else if (t == "off" || t == "stop" || t == "halt" || t == "spegni") c = TP_OFF;
        else if (t.compare(0, 2, "on") == 0 && isNumber(t.substr(2)))  { c = TP_ON;  m = atol(t.c_str() + 2); }
        else if (t.compare(0, 3, "off") == 0 && isNumber(t.substr(3))) { c = TP_OFF; m = atol(t.c_str() + 3); }
        else { unknown++; continue; }
        if (cmd == TP_NONE) { cmd = c; cmdTok = i; mins = m; }
    }
    // a subject with two or more foreign words is not a command ("50% off everything on sale")
    if (cmd != TP_NONE && unknown >= 2) { cmd = TP_NONE; mins = 0; }
    // a reply to one of our notifications never switches the pump ("Re: PUMP-PLC: pump ON")
    if (out.replyToUs) { out.cmd = TP_STATUS; return out; }

    if ((cmd == TP_ON || cmd == TP_OFF) && mins == 0 && cmdTok >= 0) {
        for (int i = cmdTok + 1; i < n; i++) {
            if (isNumber(tok[i])) { mins = atol(tok[i].c_str()); if (mins == 0) mins = -1; break; }
            if (!isFiller(tok[i])) break;
        }
    }
    if ((cmd == TP_ON || cmd == TP_OFF) && mins != 0 && (mins < 1 || mins > 1440)) { out.cmd = TP_BAD_TIMER; return out; }
    out.cmd = cmd; out.minutes = mins;
    return out;
}

// ---------------------------------------------------------------------------------------------
// headers
// ---------------------------------------------------------------------------------------------
std::string tpHeader(const char* block, const char* name) {
    if (!block || !name) return "";
    size_t n = strlen(name);
    const char* p = block;
    while (*p) {
        if (strncasecmp(p, name, n) == 0 && p[n] == ':') {
            p += n + 1;
            std::string v;
            while (*p) {
                if (*p == '\r') { p++; continue; }
                if (*p == '\n') {
                    if (p[1] == ' ' || p[1] == '\t') { p++; while (*p == ' ' || *p == '\t') p++; v += ' '; continue; }   // folded line
                    break;
                }
                v += *p++;
            }
            return trim(v);
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return "";
}

std::string tpAddress(const std::string& from) {
    std::string s = lower(from);
    size_t lt = s.rfind('<'), gt = s.rfind('>');
    if (lt != std::string::npos && gt != std::string::npos && gt > lt) s = s.substr(lt + 1, gt - lt - 1);
    s = trim(s);
    size_t at = s.find('@');
    if (at == std::string::npos || at == 0 || at + 1 >= s.size()) return "";
    // a bare "name@host" possibly surrounded by words: keep the token that holds the @
    size_t a = s.find_last_of(" \t\"'(", at); a = (a == std::string::npos) ? 0 : a + 1;
    size_t b = s.find_first_of(" \t\"')", at); if (b == std::string::npos) b = s.size();
    return s.substr(a, b - a);
}

bool tpSenderAllowed(const std::string& addrIn, const std::string& listIn) {
    std::string addr = lower(trim(addrIn)), list = lower(listIn);
    if (addr.empty()) return false;
    size_t i = 0;
    while (i < list.size()) {
        while (i < list.size() && (list[i] == ',' || list[i] == ';' || isspace((unsigned char)list[i]))) i++;
        size_t s = i;
        while (i < list.size() && list[i] != ',' && list[i] != ';' && !isspace((unsigned char)list[i])) i++;
        if (i == s) continue;
        std::string e = list.substr(s, i - s);
        if (e == addr) return true;
        if (e[0] == '@' && e.size() > 3 && addr.size() > e.size() && addr.compare(addr.size() - e.size(), e.size(), e) == 0) return true;
    }
    return false;
}

static int b64v(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
std::string tpDecodeMimeWords(const std::string& s) {
    std::string out; size_t i = 0;
    while (i < s.size()) {
        size_t a = s.find("=?", i);
        if (a == std::string::npos) { out += s.substr(i); break; }
        size_t q1 = s.find('?', a + 2);
        size_t q2 = (q1 == std::string::npos) ? q1 : s.find('?', q1 + 1);
        size_t end = (q2 == std::string::npos) ? q2 : s.find("?=", q2 + 1);
        if (end == std::string::npos || q2 != q1 + 2) { out += s.substr(i); break; }
        out += s.substr(i, a - i);
        char enc = (char)tolower((unsigned char)s[q1 + 1]);
        std::string txt = s.substr(q2 + 1, end - q2 - 1);
        if (enc == 'q') {
            for (size_t k = 0; k < txt.size(); k++) {
                if (txt[k] == '_') out += ' ';
                else if (txt[k] == '=' && k + 2 < txt.size() + 0 && isxdigit((unsigned char)txt[k + 1]) && isxdigit((unsigned char)txt[k + 2])) {
                    char hex[3] = { txt[k + 1], txt[k + 2], 0 }; out += (char)strtol(hex, nullptr, 16); k += 2;
                } else out += txt[k];
            }
        } else if (enc == 'b') {
            int val = 0, bits = -8;
            for (char c : txt) { int v = b64v(c); if (v < 0) continue; val = (val << 6) | v; bits += 6; if (bits >= 0) { out += (char)((val >> bits) & 0xFF); bits -= 8; } }
        } else out += txt;
        i = end + 2;
        // whitespace between two encoded words is not part of the text
        size_t j = i; while (j < s.size() && isspace((unsigned char)s[j])) j++;
        if (j < s.size() && s.compare(j, 2, "=?") == 0) i = j;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// dates and versions
// ---------------------------------------------------------------------------------------------
static long long daysFromCivil(int y, int m, int d) {     // days since 1970-01-01 (H. Hinnant)
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}
bool tpInternalDate(const char* line, time_t* out) {
    const char* p = stristr(line, "INTERNALDATE \"");
    if (!p) return false;
    p += 14;
    while (*p == ' ') p++;
    int d = 0, y = 0, hh = 0, mm = 0, ss = 0, tz = 0; char mon[4] = {0}; char sign = '+';
    if (sscanf(p, "%d-%3[A-Za-z]-%d %d:%d:%d %c%d", &d, mon, &y, &hh, &mm, &ss, &sign, &tz) < 6) return false;
    static const char* months = "janfebmaraprmayjunjulaugsepoctnovdec";
    char m3[4] = { (char)tolower((unsigned char)mon[0]), (char)tolower((unsigned char)mon[1]), (char)tolower((unsigned char)mon[2]), 0 };
    const char* f = strstr(months, m3);
    if (!f || (f - months) % 3 != 0) return false;
    int m = (int)(f - months) / 3 + 1;
    if (y < 2020 || d < 1 || d > 31) return false;
    long long t = daysFromCivil(y, m, d) * 86400LL + hh * 3600 + mm * 60 + ss;
    int off = (tz / 100) * 3600 + (tz % 100) * 60;
    t += (sign == '-') ? off : -off;
    *out = (time_t)t;
    return true;
}

int tpCompareVersions(const char* a, const char* b) {
    if (!a) a = ""; if (!b) b = "";
    while (*a == 'v' || *a == 'V' || *a == ' ') a++;
    while (*b == 'v' || *b == 'V' || *b == ' ') b++;
    for (int part = 0; part < 4; part++) {
        long x = 0, y = 0;
        while (isdigit((unsigned char)*a)) x = x * 10 + (*a++ - '0');
        while (isdigit((unsigned char)*b)) y = y * 10 + (*b++ - '0');
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++; if (*b == '.') b++;
    }
    return 0;
}
