#include "ntp_time.h"
#include "config.h"
#include <time.h>

void ntpInit() {
    // ESP32 Arduino usa SNTP built-in — nessuna libreria extra necessaria
    configTime(NTP_TZ_OFFSET, 0, NTP_SERVER);
}

bool ntpIsSynced() {
    struct tm tm;
    return getLocalTime(&tm, 0);
}

String ntpGetTimestamp() {
    struct tm tm;
    if (!getLocalTime(&tm, 0)) return "??:??:??";
    char buf[20];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
    return String(buf);
}
