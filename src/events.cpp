#include "events.h"
#include "system_health.h"

#define EV_SLOTS 48
struct Ev { uint32_t seq; uint32_t atS; char kind[10]; char src[9]; char detail[120]; int8_t on; int8_t lvl; };
static Ev       _ev[EV_SLOTS];
static int      _head = 0, _count = 0;     // ring: oldest at _head
static uint32_t _seq = 0;

static String jsonEsc(const char* s) {
    String r; r.reserve(strlen(s) + 8);
    for (const char* p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { r += '\\'; r += (char)c; }
        else if (c < 0x20) r += ' ';
        else r += (char)c;
    }
    return r;
}

void evAdd(const char* kind, const char* source, const String& detail, int pumpOn, int levelPct) {
    if (_count == EV_SLOTS) { _head = (_head + 1) % EV_SLOTS; _count--; }
    Ev& e = _ev[(_head + _count) % EV_SLOTS];
    _count++;
    e.seq = ++_seq; e.atS = uptimeS();
    strlcpy(e.kind, kind, sizeof(e.kind));
    strlcpy(e.src, source ? source : "", sizeof(e.src));
    strlcpy(e.detail, detail.c_str(), sizeof(e.detail));
    e.on = (int8_t)pumpOn; e.lvl = (int8_t)levelPct;

    String line;
    if (!strcmp(kind, "pump_on")) line = "PUMP ON";
    else if (!strcmp(kind, "pump_off")) line = "PUMP OFF";
    else if (!strcmp(kind, "level")) line = "Level " + String(levelPct) + "%";
    else line = kind;
    if (source && *source) { line += " ["; line += source; line += "]"; }
    if (detail.length()) { line += " "; line += detail; }
    addLogEntry(line.c_str());
}

int evPending() { return _count; }

String evJson(int max, size_t maxBytes) {
    String j = "[";
    uint32_t now = uptimeS();
    for (int i = 0; i < _count && i < max; i++) {
        const Ev& e = _ev[(_head + i) % EV_SLOTS];
        String one = "{\"s\":" + String(e.seq) + ",\"ago\":" + String(now - e.atS) + ",\"k\":\"" + e.kind + "\"";
        if (e.on >= 0)  one += String(",\"on\":") + (e.on ? "true" : "false");
        if (e.lvl >= 0) one += ",\"lvl\":" + String((int)e.lvl);
        if (e.src[0])   one += ",\"src\":\"" + jsonEsc(e.src) + "\"";
        if (e.detail[0]) one += ",\"d\":\"" + jsonEsc(e.detail) + "\"";
        one += "}";
        if (j.length() + one.length() + 2 > maxBytes) break;
        if (j.length() > 1) j += ",";
        j += one;
    }
    j += "]";
    return j;
}

void evAck(uint32_t seq) {
    while (_count > 0 && _ev[_head].seq <= seq) { _head = (_head + 1) % EV_SLOTS; _count--; }
}
