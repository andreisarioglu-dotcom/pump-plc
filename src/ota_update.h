#pragma once
#include <Arduino.h>

// ============================================================================
// ota_update — aggiornamento firmware REMOTO via HTTPS pull.
//
// Il PLC controlla periodicamente (e su richiesta dalla dashboard) un URL
// base configurabile:
//     <base>/version.txt   — una riga con la versione remota (es. "1.0.1")
//     <base>/firmware.bin  — il binario compilato (pio run → firmware.bin)
// Se la versione remota è diversa da FW_VERSION, scarica il .bin nello slot
// OTA inattivo (partizioni default_8MB.csv: ota_0/ota_1) e riavvia.
//
// Funziona da QUALSIASI rete: è il dispositivo che esce verso internet in
// HTTPS — nessuna porta aperta sul router, nessuna VPN.
//
// Hosting consigliato: repo GitHub pubblico, URL raw:
//     https://raw.githubusercontent.com/<user>/<repo>/main/ota
//
// Sicurezza: prima del download la pompa viene forzata OFF; al riavvio i relè
// tornano fisicamente a riposo (pompa OFF) come per qualsiasi reboot.
// Impostazioni in NVS namespace "ota" (url, check_h, enabled) — dashboard web.
// ============================================================================

void otaInit();          // carica impostazioni NVS (chiamare in setup())
void otaProcess();       // chiamare nel loop(): check periodico + manuale

// Async-safe (chiamabile da handler web): richiede un check al prossimo loop
void otaRequestCheck();

// Impostazioni (per web_server)
String otaGetUrl();
int    otaGetCheckHours();
bool   otaGetEnabled();
bool   otaSetSettings(const String& url, int checkHours, bool enabled);

// Stato ultimo check per la UI ("Idle", "Up to date", "Failed: ...", ecc.)
String otaGetStatus();
