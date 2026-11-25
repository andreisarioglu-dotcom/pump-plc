#include "ntp_time.h"
#include "config.h"
#include <time.h>

void ntpInit() {
    // South Australia with daylight saving (1.x used a fixed UTC+10: half an hour or more off)
    configTzTime(TZ_POSIX, NTP_SERVER, "time.google.com");
}
bool ntpIsSynced() { return time(nullptr) > 1700000000; }
String ntpGetTimestamp() {
    if (!ntpIsSynced()) return "--:--";
    time_t t = time(nullptr); struct tm tm; localtime_r(&t, &tm);
    char buf[20];
    strftime(buf, sizeof(buf), "%d %b %H:%M:%S", &tm);
    return String(buf);
}
