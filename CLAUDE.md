# PUMP-PLC — CLAUDE.md

## 2.0.0 (25 Nov 2026) — read this first; everything below the line is the 1.x history

**What it is now.** `control.cpp` is the only code that closes the relay. Inputs: Gasbot level emails
(`mailbox.cpp`), Zeus (`zeus_link.cpp`, table/RPC side in zeus-farm-app `supabase/migrations/20270201_pump_controller.sql`,
docs/PUMP_CONTROLLER.md there), the controller's own page (`web_server.cpp`), email orders (`mailbox.cpp`).
Pure text parsing in `text_parse.cpp`, tested on the Mac: `tools/host_tests/run.sh`.

**Why 1.x did not work (found Nov 2026)**
- Update: `publish_ota.sh` died at `git commit` on a stale `.git/index.lock` (14 Jul), so 1.0.2 never reached GitHub
  (still 1.0.1 there). On the controller auto-update is off and the URL empty by default. And 1.x installs any
  *different* version: with auto-update on it would have downgraded 1.0.2 → 1.0.1.
- STALE_DATA: Gasbot writes only when a threshold is crossed (days apart), so 24 h after any level email the
  controller locked itself and refused every ON order (email and page) until the next level email.
- First email order after a restart was swallowed (`_lastUID` stayed -1 while the inbox was empty).
- Every non-Gasbot email in the inbox was treated as an order from anybody, answered and archived.
- After manual mode timed out the pump could stay ON with no run limit.
- A Gasbot email without "is now" was read as level 70% (the tank is called "... shed 70% = OF ...").
- **The Gmail app password and the WiFi password are inside `ota/firmware.bin` 1.0.0 / 1.0.1 on the public GitHub
  repo.** Revoke that app password and make a new one; the 2.x public build holds no password (`public_build.h`,
  checked by `publish_ota.sh`).

**Build.** Two environments (`platformio.ini`): `esp32s3_relay` = private, passwords of `src/config.h` inside, for USB
or `tools/update_over_lan.sh`; `ota` = public, for GitHub. Build files live in `~/.pio-build/pump-plc` because
`~/Documents` is on iCloud and stalled the compiler.

**First 2.x on the controller that runs 1.x** (no USB): `tools/update_over_lan.sh`, then on the controller's page set
the Update URL it prints and press "Check for Update Now". 2.x copies WiFi and mailbox logins into NVS on first start.
Then paste the Zeus link code on the new page. **Later updates:** raise `FW_VERSION` in `config.h` and
`config.h.example`, add to `ota/changelog.txt`, run `./publish_ota.sh`.

**Not tested on the board yet:** 2.0.0 compiles (both environments) and the parsers pass 67 host checks, but nothing
has run on the hardware. First start: watch the serial log, try `level 58` / `level 72` on the serial console with the
pump breaker off, then one email order and one order from Zeus.

**Kept from 1.x unchanged:** `pump_controller.cpp`, `alarm_io.cpp`, `smtp_raw.cpp`, `wifi_manager.cpp` (now also
stores a working config.h network in NVS), `pins.h`. A copy of the 1.0.2 sources is in `backup-v1.0.2/` (git-ignored).

---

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
| 7 | agbot_email_parser — IMAP read-only, parsing email AgBot | ✅ Completo — adattato al formato Gasbot reale (2026-07-06), 14 unit test host-side OK. Test sul campo con flash pendente |
| 8 | manual_command_email — IMAP comandi + SMTP risposte | ✅ Completo — SMTP raw (2026-07-10): conferme comandi, notifica IP al boot, timer onNN/offNN. Test sul campo con flash pendente |
| 9 | ntp_time | ✅ Completo (usa SNTP built-in ESP32) |
| 10 | Test integrato end-to-end + cablaggio fisico pompa | 🔲 Da fare dopo task 7-8 |
| 11 | Fix Safari/iOS + comandi email flessibili + email transizioni pompa + email post-OTA | ✅ Completo (2026-07-13), FW 1.0.2 — 43 unit test parser host-side OK. Flash e test sul campo pendenti |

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
    ├── agbot_email_parser.h/cpp — parsing email AgBot/Gasbot (Task 7 ✅)
    ├── manual_command_email.h/cpp — comandi email via IMAP (Task 8 parziale)
    ├── imap_raw.h/cpp          — client IMAP raw su TLS (WiFiClientSecure)
    ├── smtp_raw.h/cpp          — client SMTP raw su TLS (invio conferme/notifiche)
    ├── wifi_manager.h/cpp      — STA con credenziali NVS + AP provisioning captive portal
    ├── ota_update.h/cpp        — OTA remoto pull HTTPS (version.txt + firmware.bin)
    └── ntp_time.h/cpp          — sync orario SNTP
```

---

## Architettura e decisioni chiave

### Fail-safe pompa (CRITICO — non modificare senza ragione)

- **CH2 = ridondanza di CH1** (2026-07-06): `setPumpAllowed()` pilota SEMPRE
  entrambi i relè. Cablaggio consigliato: contatti NO di CH1 e CH2 in **SERIE**
  (pompa gira solo se entrambi eccitati → qualunque guasto singolo = pompa OFF).
  In parallelo coprirebbe solo il guasto "contatto che non chiude", ma un
  contatto incollato terrebbe la pompa accesa. Decidere con l'elettricista.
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

### WiFi manager — AP provisioning (wifi_manager.cpp, 2026-07-06)

- Boot: `wifiManagerConnect()` — credenziali da NVS namespace `"wifi"` (chiavi
  `ssid`/`pass`); se NVS vuoto, fallback a `WIFI_SSID`/`WIFI_PASSWORD` di config.h.
  Le credenziali salvate dal portal hanno quindi PRIORITÀ su config.h.
- Se la STA non si connette entro `WIFI_CONNECT_TIMEOUT_MS` (20s — rete non trovata
  o password sbagliata) → `wifiManagerStartAP()`: softAP `AP_SSID`/`AP_PASSWORD`
  ("PUMP-PLC-SETUP" / "admin123" — WPA2 richiede min 8 char, "admin" da solo non valido),
  IP 192.168.4.1, DNS wildcard captive portal (i telefoni aprono la pagina da soli).
- Portal (inglese, mobile): scan reti async (`/scan` JSON), click sulla rete
  compila il form, POST `/save` → NVS → reboot differito 1.5s (mai ESP.restart()
  dentro un handler async).
- In AP mode: pompa OFF (fail-safe default), web server principale NON avviato
  (il portal usa la porta 80), niente NTP/email, `setup()` esce subito dopo
  `wifiManagerStartAP()`. `loop()` chiama `wifiManagerProcess()` (DNS + reboot
  differito + retry STA ogni 5 min: se il router era solo giù, riavvio pulito
  appena riconnesso). LED = STATE_WIFI_RECONNECTING (viola lampeggiante).
- `onWifiEvent` in main.cpp ha guardia `wifiManagerIsAPMode()` — gli eventi
  STA_DISCONNECTED dei retry non toccano lo stato sistema.
- Usa `DNSServer` (built-in arduino-esp32) — nessuna nuova libreria in lib_deps.

### Web server

- `ESPAsyncWebServer` su porta 80 — non blocca il loop principale
- I callback async settano `_pendingCommand` (std::atomic) — processato nel loop da `webServerProcess()`
- HTTP Basic Auth su tutti gli endpoint
- Auto-refresh JSON ogni 5 secondi via JavaScript

### AgBot email parser (agbot_email_parser.cpp)

- **Formato email Gasbot reale (confermato 2026-07-06)**: mittente `notification@gasbot.io`,
  subject `"Agbot Notification"` (nessuna %), body:
  `"Agbot Liquid Monitor: Maitland C Shed fill level has crossed 87% threshold and is now 88%"`
  → DUE percentuali nel body: soglia attraversata (87%) e livello attuale (88%)
- Fetch via `imapFetchRecentWithBody()` — usa `_agbotLastUID` separato da `_lastUID`
  di `imapFetchRecent` (due funzioni completamente indipendenti, zero interferenze)
- Fetch IMAP in DUE comandi per UID (helper `_fetchLiteralItem` in imap_raw.cpp):
  1. `BODY.PEEK[HEADER.FIELDS (SUBJECT)]` — solo il subject
  2. `BODY.PEEK[TEXT]<0.2048>` — solo il CORPO, primi 2KB
  Il vecchio `BODY.PEEK[]<0.2048>` prendeva header+body: gli header Gmail reali
  (DKIM/ARC/Received) superano da soli i 2KB → il body non entrava mai nella
  finestra, e un literal esattamente = 2048 veniva scartato come "anomalo".
  Ora i literal oversize vengono letti e scartati (drain) per tenere il protocollo in sync.
- Filtro `FROM "AGBOT_SENDER_DOMAIN"` nel `UID SEARCH` — solo email AgBot vengono
  fetchate e cancellate; le email di comando manuale restano intatte per `imapFetchRecent`.
  `AGBOT_SENDER_DOMAIN = "gasbot.io"` (match substring sul From)
- Estrazione percentuale a due livelli (`extractPercentage`):
  1. **Ancora `"is now NN%"`** (case-insensitive, prima % entro 40 char dall'ancora;
     con più occorrenze vince l'ultima) — body prima, poi subject
  2. Fallback formato sconosciuto: ULTIMA occorrenza di `\d+(\.\d+)?\s*%` (subject, poi body)
  Prima dell'estrazione il body passa per `_decodeQuotedPrintable` (rimozione soft
  break `=\r\n` che possono spezzare il numero a metà riga, decodifica `=XX`).
  Logica verificata con 14 unit test host-side (email reale → 88%, QP split, decimali,
  case-insensitive, soglie 60/71, fallback, nessuna %)
- Debug: `agbotTestInject("real")` inietta la replica esatta dell'email Gasbot reale (atteso 88%)
- Logica pompa (rispetto MANUAL): `<= LOW` → ON, `>= HIGH` → OFF, fascia media →
  nessuna azione. In STATE_MANUAL: watchdog resettato ma pompa invariata.
- PUMP_MODE: gestito con `#if PUMP_MODE == PUMP_MODE_FILL / PUMP_MODE_DRAIN` in
  `_applyAgbotLevel` — cambio config.h sufficiente per invertire la logica
- Soglie in NVS namespace `"agbot"` (chiavi `low_pct`, `high_pct`, `pump_max_h`),
  configurabili a runtime via dashboard web (`/api/agbot/settings`)
- PUMP_ON_MAX: timer locale `_agbotPumpOnMs` — se pompa ON da AgBot per più di
  `_maxHours` ore senza email >= HIGH: spegnimento automatico + notifica email
- Buffer `_agbotEmailBuf[2048]` statico (non sullo stack): evita pressione sullo
  stack FreeRTOS (~8KB totale per il task main)
- Alternanza IMAP in `main.cpp`: AgBot e manual command si alternano ogni
  `EMAIL_POLL_INTERVAL_MS` — mai due sessioni IMAP back-to-back (WDT 30s)

### Mittenti email configurabili + feedback LED (2026-07-06)

- **Comandi manuali**: accettati SOLO dal mittente in NVS `"email"/"cmd_from"`
  (default `EMAIL_OWNER`). `imapFetchRecent` ora accetta `fromFilter` — questo
  fixa anche un bug serio: senza filtro, il check comandi processava e CANCELLAVA
  qualunque email nuova, incluse le Gasbot destinate all'altro parser.
- `imapFetchRecent` accetta anche `notFromFilter`: il check comandi passa il
  mittente AgBot come esclusione (`NOT FROM`) — mai processare/cancellare email
  livello anche se i due mittenti si sovrappongono (test con sample dallo stesso
  account). ATTENZIONE: se cmd_from è un sottoinsieme di agbot_from (es. test
  con agbot_from="gmail.com" e cmd_from="...@gmail.com") i comandi vengono
  esclusi del tutto finché i mittenti si sovrappongono.
- **Prima run AgBot**: rimosso lo skip iniziale (`_agbotLastUID` init) — le email
  processate vengono cancellate, quindi ciò che è in inbox è non-processato per
  definizione. Eventi livello idempotenti → sicuro rielaborare dopo reboot.
  Lo skip prima-run resta per i COMANDI (non idempotenti: un "on" vecchio non
  deve riaccendere la pompa dopo un reboot).
- **Mittente AgBot**: NVS `"email"/"agbot_from"` (default `AGBOT_SENDER_DOMAIN`).
- Entrambi configurabili dalla dashboard (card "Email Settings",
  `/api/email/settings` GET/POST). Init: `manualCommandEmailInit()` in setup().
- **Dashboard interamente in inglese** (UI + log entries in tutto il codebase;
  i messaggi Serial restano in italiano).
- **LED overlay** (alarm_io): `ledFlashEmail()` ciano lampeggiante 1.5s a ogni
  email processata (AgBot o comando); `ledFlashWifiOk()` ciano fisso 2s su
  GOT_IP. Overlay non bloccante, priorità su tutti gli stati.
- **Beep connessione persa**: doppio beep basso (600Hz) ogni 60s in
  STATE_WIFI_RECONNECTING (incluso AP provisioning) — `WIFI_BEEP_MS` in alarm_io.cpp.

### Comandi email + SMTP raw + notifica IP (2026-07-10)

- **smtp_raw.cpp**: client SMTP raw su TLS implicito (smtp.gmail.com:465), stesso
  stile di imap_raw. EHLO → AUTH LOGIN (base64 encoder interno, verificato con
  test vectors RFC) → MAIL FROM → RCPT TO → DATA (dot-stuffing) → QUIT.
  Timeout totale 20s, per-riga 8s.
- **Admin email = NVS `"email"/"cmd_from"`** (default `EMAIL_OWNER`):
  destinatario di tutte le email in uscita (notifica IP, conferme, allarmi).
  Configurabile dalla dashboard ("Admin email", card Email Settings).
  Validazione: indirizzo completo con `@`, no spazi (serve come RCPT TO).
  **Comandi accettati da QUALSIASI mittente** (richiesta 2026-07-10): il filtro
  FROM è stato rimosso dal check comandi (resta il NOT FROM AgBot). ATTENZIONE:
  chiunque scriva alla casella del PLC può comandare la pompa, e ogni email
  estranea (spam/newsletter) viene cancellata + genera una risposta "unknown
  command" all'admin.
- **Comandi email** (subject, case-insensitive): `on`, `off`, `onNN` (ON per NN
  minuti, 1-1440, poi OFF automatico), `offNN` (OFF tra NN minuti), `auto`,
  `status`. OGNI comando riceve una email di conferma, inclusi comandi
  sconosciuti (risposta con lista comandi validi) e comandi rifiutati per
  STALE_DATA (on/onNN rifiutati come da fail-safe; off/auto sempre accettati).
- **Timer onNN/offNN**: `_timerEndMs` con aritmetica signed (safe su overflow
  millis). Alla scadenza: pompa OFF + email "timer expired". Il timer entra in
  MANUAL; un comando web esplicito lo CANCELLA (`manualCmdCancelTimer()` in
  `webServerProcess`) — un comando dalla dashboard ha priorità su un timer
  email precedente. `on`/`off`/`auto` semplici cancellano il timer.
- **Notifica IP al boot**: `notifyIpAddress()` su GOT_IP (flag volatile settato
  dal WiFi event task) → email all'admin con URL dashboard, SSID, RSSI e stato.
  Parte anche a ogni riconnessione (IP potenzialmente cambiato).
- **Coda outbound** (`_outbox[4]`, retry max 3, min 10s tra tentativi):
  i callback IMAP NON inviano mai SMTP direttamente — accodano via
  `queueNotificationEmail()`. `manualCommandEmailProcess()` (ogni loop) invia
  al massimo UNA email per iterazione e ritorna true se l'ha fatto: in quel
  caso `loop()` salta la sessione IMAP di quell'iterazione. Mai SMTP (20s) +
  IMAP (25s) nello stesso ciclo → il WDT hardware (30s) non scatta mai.
- `sendStatusEmail(context)` (usata da agbot parser per PUMP_ON_MAX e formato
  sconosciuto) ora è implementata: accoda email con subject "PUMP-PLC: <context>"
  e body di stato completo (pompa, modo, livello, timer, IP, uptime, versione).
- Logica dispatch comandi verificata con 20 unit test host-side (on/off/onNN/
  offNN/limiti 1-1440/input malformati).

### Fix Safari/iOS + comandi flessibili + notifiche transizioni + email post-OTA (2026-07-13, FW 1.0.2)

- **Cookie di sessione (web_server.cpp)**: iOS Safari NON ri-invia le credenziali
  Basic Auth sulle `fetch()` JavaScript (Chrome sì) → su iPhone tutte le API
  rispondevano 401 e i campi settings restavano vuoti. Fix: al primo load
  autenticato di "/" viene emesso un cookie `PLCSESS=<token>` (token casuale
  per-boot, Max-Age 7gg), accettato come alternativa alla Basic Auth su tutte
  le API. In più: `Cache-Control: no-store` su tutte le risposte (helper
  `sendJson`), fetch JS con `cache:'no-store'` + errore esplicito su non-2xx +
  retry automatico (3 tentativi, 2.5s) sui tre loader di settings.
- **Parser comandi email flessibile (`_parseCommand`)**: tollera prefissi
  Re:/Fwd:/R:/I: (anche ripetuti), punteggiatura, parole di contorno ("Please
  turn the pump ON"), sinonimi (start/stop/state/info), timer separato
  ("on 10", "off in 30 min") oltre a on10/off25. Regole di sicurezza:
  (1) subject contenente "pump-plc" = risposta a una NOSTRA notifica → mai
  on/off/auto, risponde sempre con status ("Re: PUMP-PLC: pump ON" non
  riaccende la pompa); (2) anti-spam: ≥2 parole sconosciute nel subject →
  unknown command ("50% off everything sale!" non tocca la pompa — comandi
  accettati da qualsiasi mittente, serve prudenza). Timer fuori range 1-1440 →
  risposta dedicata "invalid timer". 43 unit test host-side (replica shim
  String, /tmp — rifare estraendo `_parseCommand` con awk se serve).
- **Email a ogni transizione pompa**: `pumpSetChangeCallback()` in
  pump_controller — scatta SOLO su vere transizioni ON<->OFF, qualunque causa
  (web, email, AgBot, STALE_DATA, timer, PUMP_ON_MAX, Serial, OTA). La callback
  (`notifyPumpStateChanged` in manual_command_email) setta un flag; la email
  è accodata in `manualCommandEmailProcess()` al giro dopo, così la log entry
  del chiamante è già scritta e finisce nella email come "Reason".
  Anti-doppione: i punti che inviano GIÀ una propria email per la stessa
  transizione (conferme comandi email, timer expired, PUMP_ON_MAX) alzano
  `_pumpNotifySuppress` attorno alla `setPumpAllowed()`
  (`manualCmdSuppressPumpNotify()`/`manualCmdClearPumpSuppress()` per moduli
  esterni). Registrata in setup() DOPO `pumpControllerInit()`: il boot non
  genera notifiche. Side effect utile: STALE_DATA che forza pompa OFF ora
  genera email (chiude parte del TODO "Allarme STALE_DATA via email"; se la
  pompa era già OFF non parte nulla).
- **Email post-aggiornamento OTA**: NVS "ota"/"boot_ver" = ultima versione
  avviata. Al boot, se diversa da FW_VERSION (e non primo avvio) → email
  all'admin in inglese con versione vecchia→nuova + changelog scaricato da
  `<url>/changelog.txt` (best effort, troncato a 1800 char, cache-buster CDN).
  Inviata ~20s dopo il boot (dopo la notifica IP), una sola volta. Rileva
  anche i flash locali via USB (comunque utile).
- **Budget WDT**: `manualCmdDeferSmtp()` posticipa la sessione SMTP di ≥10s —
  chiamata dopo ogni operazione HTTP lunga di ota_update (check versione,
  fetch changelog): mai HTTP (15s) + SMTP (20s) nella stessa iterazione.
- **Serial r1on/r1off**: ora scrivono una log entry (usata come Reason nella
  email di transizione).

### OTA remoto — pull HTTPS (ota_update.cpp, 2026-07-06)

- **Pull, non push**: il PLC esce verso internet in HTTPS — funziona da qualsiasi
  rete, zero porte aperte sul router. Partizioni `default_8MB.csv` (ota_0/ota_1) già ok.
- URL base configurabile (dashboard card "Firmware (Remote OTA)", NVS `"ota"`):
  il PLC scarica `<url>/version.txt` (una riga, es. "1.0.1") e se diversa da
  `FW_VERSION` scarica `<url>/firmware.bin` nello slot inattivo e riavvia.
- Check automatico: 1 min dopo il boot, poi ogni `check_h` ore (default 6, se
  "Auto update" attivo). Check manuale: bottone "Check for Update Now"
  (`/api/ota/check` → flag atomico → `otaProcess()` nel loop, mai nell'handler async).
- Durante il download: `esp_task_wdt_reset()` nel loop di lettura (il WDT 30s
  non scatta), pompa forzata OFF prima del flash, timeout complessivo 5 min.
- **Flusso di pubblicazione update**:
  1. Incrementare `FW_VERSION` in config.h (E in config.h.example per coerenza)
  2. `pio run` → binario in `.pio/build/esp32s3_relay/firmware.bin`
  3. Copiare `firmware.bin` + `version.txt` (contenente la nuova versione) +
     `changelog.txt` (modifiche in inglese — finisce nella email post-update)
     in una cartella servita via HTTPS — es. repo GitHub pubblico, URL
     `https://raw.githubusercontent.com/<user>/<repo>/main/ota`
  4. Il PLC si aggiorna al prossimo check (o subito con "Check Now")
  5. Al primo boot con la nuova versione il PLC invia all'admin la email
     "firmware updated" con vecchia/nuova versione + changelog
- HTTPClient con `setInsecure()` (niente pinning) + follow redirects (GitHub).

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
| B | **Sample email AgBot**: mittente reale + esempio subject/body | Confermato 2026-07-06: `notification@gasbot.io`, "…is now 88%" — parser adattato | ✅ Risolto |
| C | Soglia watchdog STALE_DATA: 24h è il default, ok? | `STALE_DATA_TIMEOUT_MS` in config.h | ❌ Non confermato |
| D | Timeout MANUAL: 6h o "fino al prossimo evento AgBot"? | `MANUAL_MODE_TIMEOUT_MS` in config.h | ❌ Non confermato |

---

## TODO tecnici

- [x] **Task 7 — formato email AgBot reale**: parser adattato all'email Gasbot vera
  (2026-07-06). Ancora "is now NN%", decodifica QP, fetch BODY.PEEK[TEXT] separato
  dagli header, `AGBOT_SENDER_DOMAIN = "gasbot.io"`. 14 unit test host-side OK.
- [ ] **Task 7 — verifica sul campo**: flashare e attendere la prossima email Gasbot
  reale (o testare subito via Serial con `agbotTestInject("real")` se DEBUG_AGBOT attivo).
  NB: la build firmware va fatta localmente con `pio run` (non possibile nel sandbox).
- [x] **Task 8 — IMAP comandi**: `manual_command_email.cpp` funzionante
  - on/off/auto/status via subject — testato sul campo ✅
  - Usa `imap_raw.cpp` (raw TLS) invece di ESP Mail Client (incompatibile con Gmail)
- [x] **Task 8 — SMTP risposte**: fatto 2026-07-10 via smtp_raw.cpp
  - Conferma email dopo ogni comando (anche non riconosciuti) ✅
  - Notifica IP al boot/riconnessione ✅ — comandi timer onNN/offNN ✅
  - Verifica sul campo con flash pendente
- [ ] **Allarme STALE_DATA via email**: parzialmente coperto (2026-07-13) —
  se STALE_DATA forza la pompa da ON a OFF parte la email di transizione con
  reason. Resta scoperto il caso pompa GIÀ OFF quando scatta il watchdog:
  valutare una email dedicata in system_health (una sola per transizione)
- [x] **NVS provisioning WiFi**: fatto 2026-07-06 via wifi_manager (AP captive portal,
  credenziali WiFi in NVS con priorità su config.h)
- [ ] **NVS provisioning email**: migrare anche credenziali email da `config.h` a NVS
  per eliminare completamente le credenziali dal codice sorgente
- [ ] **MANUAL timeout**: decidere se resettare il timer MANUAL a ogni nuovo evento AgBot
  (attualmente scade sempre dopo 6h, indipendentemente dagli eventi AgBot)
- [ ] **Cablaggio fisico**: verificare con tester continuità NO/NC/COM su CH1 e CH2
  prima di collegare la pompa a 220VAC. CH2 è la ridondanza di CH1: contatti NO
  in serie consigliati (vedi sezione fail-safe). Coinvolgere elettricista abilitato.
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
