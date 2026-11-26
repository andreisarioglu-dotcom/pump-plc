#pragma once
// Included at the END of config.h.
//
// PUBLIC_BUILD (platformio env "ota") is the binary published on GitHub for remote updates. The repo
// is public, so that binary must not hold any password: every secret is blanked here and read from
// the controller's own memory (NVS) instead. A private build (env "esp32s3_relay", flashed by USB)
// keeps the values of config.h and copies them into NVS on first boot.
#ifdef PUBLIC_BUILD
  #undef  WIFI_SSID
  #define WIFI_SSID ""
  #undef  WIFI_PASSWORD
  #define WIFI_PASSWORD ""
  #undef  EMAIL_ADDRESS
  #define EMAIL_ADDRESS ""
  #undef  EMAIL_APP_PASSWORD
  #define EMAIL_APP_PASSWORD ""
  #undef  EMAIL_OWNER
  #define EMAIL_OWNER ""
  #undef  WEB_PASSWORD
  #define WEB_PASSWORD "changeme"
  #undef  ZEUS_LINK_CODE
  #define ZEUS_LINK_CODE ""
#endif

// Defaults for a config.h written before 2.0.0
#ifndef ZEUS_LINK_CODE
  #define ZEUS_LINK_CODE ""          // "https://<project>.supabase.co#<anon key>#<pump token>" from Zeus
#endif
#ifndef OTA_DEFAULT_URL
  #define OTA_DEFAULT_URL "https://raw.githubusercontent.com/andreisarioglu-dotcom/pump-plc/main/ota"
#endif
#ifndef TZ_POSIX
  #define TZ_POSIX "ACST-9:30ACDT,M10.1.0,M4.1.0/3"   // South Australia, daylight saving included
#endif
#ifndef EMAIL_POLL_S
  #define EMAIL_POLL_S 60            // one mailbox session a minute (levels + commands together)
#endif
#ifndef ZEUS_POLL_S
  #define ZEUS_POLL_S 15             // while the pump runs, someone has the Zeus pump page open, or a command just came
#endif
#ifndef ZEUS_IDLE_S
  #define ZEUS_IDLE_S 60             // nothing going on (2.0.1): every call is a line in Zeus's Supabase logs
#endif
#ifndef LEVEL_FRESH_S
  #define LEVEL_FRESH_S (6UL * 3600UL)   // a level email older than this is recorded but does not switch the pump
#endif
#ifndef COMMAND_FRESH_S
  #define COMMAND_FRESH_S (30UL * 60UL)  // an email command older than this is answered, never run
#endif
