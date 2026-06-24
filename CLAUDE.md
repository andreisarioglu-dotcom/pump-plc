# PUMP-PLC — CLAUDE.md

Handoff document per Claude Code. Stato del progetto, istruzioni di build,
decisioni architetturali e TODO aperti. Aggiornato dopo ogni task completato.

---

## Stato task

| # | Task | Stato |
|---|------|-------|
| 1 | PlatformIO setup, LED RGB blink, relay test via Serial | ✅ Completo |
| 2 | pump_controller — setPumpAllowed / isPumpAllowed, default OFF al boot | ✅ Completo |
| 3 | WiFi STA + config (config.h con TODO per NVS) | ✅ Completo |
| 4 | web_server — dashboard mobile + API JSON + comandi + auth | ✅ Completo |
| 5 | system_health — watchdog software STALE_DATA + esp_task_wdt | ✅ Completo |
| 6 | alarm_io — LED WS2812 + buzzer passivo, stati da spec sezione 8 | ✅ Completo |
| 7 | agbot_email_parser — IMAP read-only, parsing email AgBot | 🔲 Stub — attende sample email reale |
| 8 | manual_command_email — IMAP comandi + SMTP risposte | 🟡 IMAP comandi ✅ — SMTP risposte TODO |
| 9 | ntp_time | ✅ Completo (usa SNTP built-in ESP32) |
| 10 | Test integrato end-to-end + cablaggio fisico pompa | 🔲 Da fare dopo task 7-8 |

---

## Come buildare e flashare (per chi viene da Arduino IDE)

PlatformIO è come Arduino IDE ma più potente: gestisce librerie e board automaticamente.
Puoi usarlo in due modi — scegli quello che ti è più comodo.

---

### Opzione A — VS Code con estensione PlatformIO (raccomandato)

1. Apri **VS Code**
2. Nella barra laterale sinistra, clicca sull'icona **PlatformIO** (formichina)
3. Clicca **"Open Project"** → seleziona la cartella `/Users/andreisarioglu/Documents/PLC-PUMP`
4. In basso appare la barra PlatformIO con i pulsanti:
   - **✓ Build** (spunta) → compila il progetto
   - **→ Upload** (freccia destra) → compila e flasha sulla board
   - **🔌 Monitor** (spina) → apre il Serial Monitor (come quello di Arduino IDE)

### Opzione B — Terminale (se preferisci la riga di comando)

```bash
cd /Users/andreisarioglu/Documents/PLC-PUMP

pio run                       # solo build (come "Verify" in Arduino IDE)
pio run --target upload       # build + flash
pio device monitor            # Serial Monitor (Ctrl+C per uscire)
```

---

### Prima del primo flash: generare l'App Password Gmail

Il PLC usa Gmail per leggere le email AgBot e inviare allarmi.
Gmail richiede un'**App Password** (non la password normale del tuo account).

1. Vai su [myaccount.google.com/security](https://myaccount.google.com/security)
2. Assicurati che la **Verifica in 2 passaggi** sia attiva (obbligatorio)
3. Cerca "App Password" nella barra di ricerca di Google Account
4. Crea una nuova app password — nome: "PUMP-PLC"
5. Google ti mostra una password di 16 caratteri tipo `abcd efgh ijkl mnop`
6. Copia quella password nel file `src/config.h`:

```cpp
#define EMAIL_APP_PASSWORD "abcd efgh ijkl mnop"  // ← la tua app password
```

7. Inserisci anche le credenziali WiFi:

```cpp
#define WIFI_SSID     "nome-rete-wifi"
#define WIFI_PASSWORD "password-wifi"
```

---

### Prima di buildare: verifica flash size

La board Waveshare ESP32-S3-Relay-6CH ha quasi certamente 8MB di flash,
ma verifica prima di flashare: guarda se sul chip è stampato "8MB" o "16MB".
Se hai dubbi, il build con 8MB funziona comunque (il PLC usa solo ~1-2MB di codice).

---

### Primo avvio — cosa aspettarsi

1. Collega la board via USB-C al Mac
2. Flasha con PlatformIO (Upload)
3. Apri il Serial Monitor (115200 baud)
4. Dovresti vedere:

```
=== PUMP-PLC avvio ===
Connessione WiFi........ OK
WiFi connesso: 192.168.x.x
Web server avviato su porta 80
Boot completo. IP: 192.168.x.x
```

5. Apri `http://192.168.x.x` dal telefono → dashboard web
6. LED verde fisso = sistema OK, AUTO, pompa OFF

Se il LED è viola lampeggiante = WiFi non connesso (controlla SSID/password in config.h)

### Comandi Serial (test hardware — prima del cablaggio pompa)

```
r1on    → eccita relè CH1 (pompa ON in logica software)
r1off   → de-eccita relè CH1 (pompa OFF)
status  → stampa stato attuale pompa + sistema + uptime
```

---

## Struttura file

```
/
├── platformio.ini          — build config (board, framework, librerie)
├── .gitignore              — esclude config.h e .pio/
├── PUMP-PLC-SPEC.md        — spec originale completa (source of truth)
├── CLAUDE.md               — questo file
└── src/
    ├── main.cpp            — setup(), loop(), orchestrazione stati, WiFi
    ├── config.h.example    — template credenziali (committato)
    ├── config.h            — credenziali reali (gitignored)
    ├── pins.h              — pinout Waveshare ESP32-S3-Relay-6CH
    ├── pump_controller.h/cpp   — logica relè pompa + fail-safe
    ├── alarm_io.h/cpp          — LED WS2812 + buzzer passivo
    ├── system_health.h/cpp     — stati sistema, watchdog, log circolare
    ├── web_server.h/cpp        — dashboard HTTP, API JSON, comandi
    ├── agbot_email_parser.h/cpp — STUB — parsing email AgBot (Task 7)
    ├── manual_command_email.h/cpp — comandi email via IMAP (Task 8 parziale)
    ├── imap_raw.h/cpp          — client IMAP raw su TLS (WiFiClientSecure)
    └── ntp_time.h/cpp          — sync orario SNTP
```

---

## Architettura e decisioni chiave

### Fail-safe pompa (CRITICO — non modificare senza ragione)

- Relè CH1 cablato su contatto **NO (Normally Open)**
- `setPumpAllowed(false)` → GPIO LOW → relè a riposo → circuito pompa **aperto** (spenta)
- `setPumpAllowed(true)` → GPIO HIGH → relè eccitato → circuito pompa **chiuso** (accesa)
- `pumpControllerInit()` è la **prima chiamata** in `setup()`: pompa spenta prima di qualsiasi altro init
- Dopo crash/riavvio: il relè torna fisicamente a riposo (pompa spenta) **anche senza software**
- `systemHealthUpdate()` chiama `esp_task_wdt_reset()` ogni loop — se il loop si blocca per >30s, reset hardware

### Watchdog STALE_DATA

- Timer azzerato a ogni evento AgBot valido (`recordAgbotEvent()`)
- Se supera `STALE_DATA_TIMEOUT_MS` (24h default): stato → `STATE_STALE_DATA`, `setPumpAllowed(false)` forzato
- In `STATE_STALE_DATA`: comandi MANUAL "PUMP ON" rifiutati (sia web che email)
- Uscita da `STATE_STALE_DATA`: solo a ricezione di un nuovo evento AgBot valido

### Modalità MANUAL

- Timeout automatico dopo `MANUAL_MODE_TIMEOUT_MS` (6h default) → torna AUTO
- Timeout gestito in `systemHealthUpdate()` con `enterManualMode()` che registra il timestamp

### Web server

- `ESPAsyncWebServer` su porta 80 — non blocca il loop principale
- I callback async settano `_pendingCommand` (std::atomic) — processato nel loop da `webServerProcess()`
- HTTP Basic Auth su tutti gli endpoint
- Auto-refresh JSON ogni 5 secondi via JavaScript

### Email — IMAP raw (imap_raw.cpp)

- ESP Mail Client v3.4.24 è **incompatibile con Gmail**: `SEARCH UNSEEN` restituisce
  sequence numbers invalidi → errore "no longer exist" sistematico. Soluzione: client IMAP
  raw su `WiFiClientSecure` che bypassa completamente la libreria.
- `imap_raw.cpp` implementa il protocollo IMAP a mano: CONNECT → LOGIN → SELECT INBOX →
  UID SEARCH → UID FETCH BODY.PEEK[HEADER.FIELDS (SUBJECT)] → UID STORE +FLAGS(\Deleted) →
  EXPUNGE → LOGOUT.
- Usa UID invece di sequence numbers — stabili anche con Gmail.
- `_lastUID` statico (init -1): prima run salta tutti i messaggi esistenti e inizializza
  il massimo UID; run successive processano solo UID > _lastUID.
- Timeout complessivo 25s (`IMAP_TOTAL_TIMEOUT_MS`) protegge il loop principale dal
  bloccarsi — il watchdog hardware (30s) non scatta mai per colpa dell'IMAP.
- `manual_command_email.cpp` usa `imapFetchRecent(callback)` — subject on/off/auto/status
  già funzionanti e testati sul campo.
- Provider agnostico: host/porta/credenziali in config.h.
- Evitare Microsoft 365/Outlook (SMTP AUTH deprecato entro fine 2026).
- `agbot_email_parser.cpp` è ancora stub — riuserà `imapFetchRecent` con un callback
  diverso quando arriva il sample email AgBot.

### Librerie PlatformIO

| Libreria | Versione | Uso |
|----------|----------|-----|
| `fastled/FastLED` | ^3.9.0 | LED WS2812 (GP38) |
| `mathieucarbou/ESPAsyncWebServer` | ^3.3.8 | Web server async |
| `mathieucarbou/AsyncTCP` | ^3.3.1 | TCP layer per AsyncWebServer |
| `mobizt/ESP Mail Client` | ^3.4.19 | SMTP (Task 8 risposte) — IMAP sostituito da imap_raw |

> Se una libreria non viene trovata nel registry PlatformIO, usare l'URL GitHub nel `lib_deps`.

### NTP / fuso orario

- `NTP_TZ_OFFSET = 36000` → AEST (UTC+10). Cambiare in `39600` durante AEDT (ora legale)
- TODO futuro: usare timezone string POSIX per gestire DST automaticamente

---

## Domande aperte (da spec sezione 10)

| # | Domanda | Impatto | Stato |
|---|---------|---------|-------|
| A | **Direzione pompa**: riempimento o prelievo? | `PUMP_MODE` in config.h — logica AgBot invertita tra i due | ❌ Non confermato |
| B | **Sample email AgBot**: mittente reale + esempio subject/body | Necessario per implementare Task 7 | ❌ In attesa |
| C | Soglia watchdog STALE_DATA: 24h è il default, ok? | `STALE_DATA_TIMEOUT_MS` in config.h | ❌ Non confermato |
| D | Timeout MANUAL: 6h o "fino al prossimo evento AgBot"? | `MANUAL_MODE_TIMEOUT_MS` in config.h | ❌ Non confermato |

---

## TODO tecnici

- [ ] **Task 7**: implementare `agbot_email_parser.cpp` quando arriva il sample email
  - Aggiungere variante di `imapFetchRecent` (o riusarla con callback diverso) che legge
    anche il BODY oltre al SUBJECT se il parser AgBot ne ha bisogno
  - Determinare pattern soggetto/corpo AgBot dal sample reale
  - Parsing defensive: se formato non riconosciuto → `setAgbotParseError(true)`, no azione pompa
- [x] **Task 8 — IMAP comandi**: `manual_command_email.cpp` funzionante
  - on/off/auto/status via subject — testato sul campo ✅
  - Usa `imap_raw.cpp` (raw TLS) invece di ESP Mail Client (incompatibile con Gmail)
- [ ] **Task 8 — SMTP risposte**: `sendStatusEmail()` ancora stub
  - Inviare risposta email dopo ogni comando (anche non riconosciuti)
  - `sendStatusEmail()` usata anche per allarmi STALE_DATA
- [ ] **NVS provisioning**: migrare credenziali da `config.h` a NVS
  - Pagina web di provisioning al primo boot (quando config vuota)
  - Elimina credenziali dal codice sorgente completamente
- [ ] **MANUAL timeout**: decidere se resettare il timer MANUAL a ogni nuovo evento AgBot
  (attualmente scade sempre dopo 6h, indipendentemente dagli eventi AgBot)
- [ ] **Cablaggio fisico**: verificare con tester continuità NO/NC/COM su CH1
  prima di collegare la pompa a 220VAC (coinvolgere elettricista abilitato)
- [ ] **Flash size**: verificare con `esptool.py chip_id` che la board abbia effettivamente
  8MB flash. Se 4MB: cambiare `platformio.ini` → `flash_size=4MB`, `partitions=default.csv`
- [ ] **AEDT**: aggiornare `NTP_TZ_OFFSET` (o sostituire con timezone POSIX) per DST

---

## Verifica hardware (prima del cablaggio pompa)

1. Flash il firmware con PlatformIO
2. Aprire Serial Monitor (115200 baud)
3. Verificare sequenza boot: messaggi avvio, connessione WiFi, IP assegnato
4. LED: bianco breve al boot → verde fisso (AUTO, pompa OFF)
5. Aprire `http://<IP>` nel browser del telefono — inserire credenziali (admin/changeme)
6. Dashboard: pulsante "POMPA ON" → LED blu, relè CH1 click udibile
7. Serial: `r1on` → click relè; `r1off` → click relè inverso
8. Testare STALE_DATA: abbassare `STALE_DATA_TIMEOUT_MS` a 60000 (1 minuto), accendere
   pompa via web, aspettare — verificare che si spenga e LED diventi ambra
9. Ripristinare timeout, reflashare per produzione
