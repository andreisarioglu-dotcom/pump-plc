#pragma once

// ============================================================================
// wifi_manager — connessione STA con credenziali NVS (fallback config.h) e
// modalità provisioning: se la connessione fallisce (rete non trovata o
// password sbagliata), crea un Access Point con captive portal dove scegliere
// la rete WiFi e la password. Credenziali salvate in NVS namespace "wifi".
//
// Flusso:
//   setup():  if (!wifiManagerConnect()) wifiManagerStartAP();
//   loop():   wifiManagerProcess();   // captive portal DNS + retry + reboot
//
// In AP mode la pompa resta OFF (fail-safe di default) e il web server
// principale NON viene avviato (il portal usa la porta 80).
// ============================================================================

// Tenta la connessione STA: prima credenziali NVS, poi config.h.
// Blocca fino a WIFI_CONNECT_TIMEOUT_MS. Ritorna true se connesso.
bool wifiManagerConnect();

// Avvia l'AP di provisioning (AP_SSID / AP_PASSWORD) + captive portal.
void wifiManagerStartAP();

// true se attualmente in modalità AP provisioning.
bool wifiManagerIsAPMode();

// Da chiamare nel loop(): DNS captive portal, reboot differito dopo il
// salvataggio credenziali, retry periodico della STA con credenziali salvate.
void wifiManagerProcess();
