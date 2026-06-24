# PUMP-PLC — Specifica progetto per Claude Code

> File di handoff per Claude Code. Contiene hardware, pinout, architettura software,
> logica di controllo, fail-safe, e task di implementazione in ordine di priorità.
> Leggi tutto prima di scrivere codice — soprattutto la sezione FAIL-SAFE, è la parte
> più critica del progetto (controlla una pompa reale).

---

## 1. Obiettivo del progetto

Un PLC basato su ESP32-S3 deve accendere/spegnere una pompa idrica in base al livello
di una cisterna, monitorato da un sensore AgBot (esterno, di terzi). AgBot non espone
API self-service pubbliche: le uniche fonti di dato sono le **email di notifica** che
AgBot invia quando il livello è troppo alto o troppo basso.

Il sistema deve inoltre:
- Permettere comandi manuali (override) tramite **interfaccia web locale** (canale primario)
  e tramite **email** (canale di backup, utile da remoto).
- Rispondere a chi scrive comandi via email con un resoconto/stato.
- Avere allarme acustico (buzzer) e visivo (RGB LED) per stati di errore/allarme.
- Avere un fail-safe affidabile in caso di perdita WiFi, crash, o mancato aggiornamento
  dati per troppo tempo.

**Nota su AgBot**: confermato che non esiste un'API REST self-service pubblica
documentata. Il sito menziona "API integrations with ERP/Farm Management" solo per la
configurazione "Industrial" enterprise, che richiede contatto commerciale diretto con
AgBot. Per ora la via email è la soluzione corretta e più pragmatica. Se in futuro si
ottiene accesso a un'API ufficiale, il modulo `agbot_email_parser` può essere sostituito
da un modulo `agbot_api_client` senza toccare il resto della logica (vedi sezione 7,
architettura a moduli disaccoppiati).

---

## 2. Hardware: Waveshare ESP32-S3-Relay-6CH

### 2.1 Specifiche generali (da datasheet/wiki ufficiale Waveshare)
- MCU: ESP32-S3, Xtensa LX7 dual-core, fino a 240MHz, WiFi 2.4GHz + BLE
- Alimentazione: 7–36V DC su morsetto, oppure 5V/1A via USB Type-C
- 6 canali relè, contatto **1NO 1NC** ciascuno, rating ≤10A 250VAC / ≤10A 30VDC
- Isolamento optocoupler (PC817) + isolamento digitale + isolamento di alimentazione
  (B0505S-3WR2) sul lato relè — il lato di comando è galvanicamente isolato dal lato
  di potenza
- Interfaccia RS485 isolata onboard (per futuri sensori Modbus, non usata in v1)
- Header 40 pin compatibile Raspberry Pi Pico HAT (non usato in v1)
- USB-C per alimentazione, flashing, debug seriale
- Case ABS con montaggio su guida DIN

### 2.2 GPIO map (CONFERMATO da Waveshare Wiki ufficiale — non modificare senza verifica)

| GPIO | Funzione           | Note |
|------|---------------------|------|
| GP0  | BOOT button          | Tasto boot ESP32, non toccare in produzione |
| GP1  | Relè CH1             | **Canale pompa** (proposto, vedi 2.3) |
| GP2  | Relè CH2             | Libero — proposto per relè allarme/sirena esterna se serve |
| GP41 | Relè CH3             | Libero |
| GP42 | Relè CH4             | Libero |
| GP45 | Relè CH5             | Libero |
| GP46 | Relè CH6             | Libero |
| GP17 | UART TXD             | Convertito internamente a RS485 (non usato in v1) |
| GP18 | UART RXD             | Convertito internamente a RS485 (non usato in v1) |
| GP21 | Buzzer (passivo)     | Controllo PWM per tono variabile (allarme vs notifica) |
| GP38 | RGB LED (WS2812)     | Stato visivo del sistema |

### 2.3 Assegnazione canali per questo progetto

- **CH1 (GP1) → Pompa** (controllo primario, unico relè usato per ora)
- CH2–CH6: liberi, riservati per espansioni future (es. valvola, sirena 220V, secondo
  stadio pompa). Claude Code: lasciare il codice strutturato in modo che aggiungere un
  canale sia banale (array di relè con nome/funzione, non variabili hardcoded sparse).

### 2.4 IMPORTANTE — verifica fisica obbligatoria prima del collegamento pompa

Il relè ha contatti **NO (Normally Open) e NC (Normally Closed)**. La scelta tra i due
determina il comportamento fail-safe (vedi sezione 5 — **AGGIORNATA**: il fail-safe è
stato invertito rispetto alla prima stesura di questo documento, leggere la sezione 5
per intero anche se già letta in precedenza). Prima di cablare la pompa:

1. Verificare con un tester quale terminale è COM, quale NO, quale NC sul connettore
   del CH1 (di solito etichettati sulla scheda, ma va confermato fisicamente).
2. Il cablaggio della pompa userà il contatto **NO** (vedi sezione 5.1) — quindi la
   pompa è normalmente **disabilitata** (circuito aperto) quando il relè è a riposo
   (non eccitato, incluso il caso di PLC spento/in crash/senza alimentazione), e viene
   **abilitata solo quando il PLC è vivo e comanda attivamente l'accensione**.

Non procedere con il cablaggio elettrico della pompa (che presumibilmente è a 220VAC o
comunque a tensione superiore ai 5-36V logici della scheda) senza coinvolgere un
elettricista o verificare la normativa SA sul lavoro elettrico — Andrei non ha licenza
elettrica per lavori su impianti fissi a tensione di rete in Australia.

---

## 3. Architettura software (ESP-IDF / Arduino framework, C++)

Si raccomanda **Arduino framework su PlatformIO** (non Arduino IDE) per gestione
dipendenze pulita, build riproducibili, e perché ESP-IDF puro è overkill per questo
progetto. MicroPython è scartato: meno adatto a gestione TLS/IMAP stabile 24/7.

### 3.1 Moduli (file separati, responsabilità singola)

```
/src
  main.cpp                  -- setup(), loop(), orchestrazione stati
  config.h                  -- credenziali WiFi, IMAP, SMTP, soglie, pin (NON committare con credenziali reali — vedi 3.2)
  pump_controller.h/.cpp    -- logica relè pompa + stato corrente + fail-safe timer
  agbot_email_parser.h/.cpp -- IMAP client, parsing email AgBot, estrazione stato livello
  manual_command_email.h/.cpp -- IMAP+SMTP per comandi manuali da email proprietario
  web_server.h/.cpp         -- web server locale (dashboard + comandi + stato JSON)
  alarm_io.h/.cpp           -- buzzer (toni distinti) + RGB LED (codici colore stato)
  system_health.h/.cpp      -- watchdog, contatori errori, ultimo aggiornamento valido, reset log
  ntp_time.h/.cpp           -- sync orario (necessario per log e per timeout fail-safe coerenti)
```

### 3.2 Gestione credenziali

NON metterai mai credenziali reali in `config.h` committato. Usa:
- `config.h.example` con placeholder, committato
- `config.h` reale in `.gitignore`
- Oppure (meglio) credenziali caricate da NVS (memoria non volatile ESP32) configurabili
  via pagina web locale al primo boot, così non sono mai nel codice sorgente.

Claude Code: implementa la seconda opzione (provisioning via web a primo boot) se il
tempo lo consente — è lo standard più solido e duraturo. Se per tempistiche si parte
con `config.h`, segnalare chiaramente nel codice un TODO per migrare a NVS.

---

## 4. Logica di controllo pompa

### 4.1 Fonti di comando, in ordine di priorità

1. **AgBot email (automatico)** — fonte primaria per ON/OFF basato su livello cisterna.
2. **Comando manuale (web locale o email)** — override temporaneo. Un comando manuale
   mette il sistema in modalità "MANUAL" per una durata configurabile (default: fino al
   prossimo evento AgBot valido, o timeout configurabile, es. 6 ore — da decidere in
   base all'uso reale, parametrizzare in config).
3. **Fail-safe** — ha sempre la priorità assoluta su tutto il resto (vedi sezione 5).

### 4.2 Parsing email AgBot

Le email AgBot arrivano con subject/corpo che indicano soglia superata (alto o basso).
Claude Code dovrà:
1. Collegarsi alla casella IMAP dedicata (solo lettura, mai cancellare/modificare email
   altrui nella stessa casella se condivisa — leggere e basta, marcare come letta è ok).
2. Filtrare per mittente noto AgBot (dominio email del servizio — da confermare quando
   arriva la prima email reale di test; nel frattempo strutturare il parser con il
   mittente come costante facilmente modificabile).
3. Estrarre dal subject/corpo l'informazione: nome/ID cisterna, tipo soglia (alta/bassa),
   eventualmente il valore percentuale se presente nel testo.
4. Poiché il formato esatto del testo AgBot non è ancora noto con certezza, **scrivere
   il parser in modo defensive**: se il pattern atteso non viene trovato, NON eseguire
   nessuna azione sulla pompa, loggare l'email come "non riconosciuta", e segnalarla
   (LED giallo lampeggiante + eventualmente notifica email al proprietario "email AgBot
   non interpretata, intervento manuale necessario"). Mai un fallback "in dubbio,
   spengo/accendo a caso".
5. Logica: soglia BASSA cisterna → **accendi pompa** (riempimento). Soglia ALTA cisterna
   → **spegni pompa** (evita overflow). [Andrei: confermami che questa direzione è
   corretta per il tuo caso — dipende se la pompa riempie la cisterna o la svuota verso
   un altro uso. Ho assunto "pompa di riempimento" perché è il caso più comune in
   agricoltura per cisterne di accumulo. Se invece la pompa preleva dalla cisterna per
   irrigare/distribuire, la logica va invertita: basso livello → spegni (evita di far
   girare a secco), alto livello → accendi. Claude Code: implementa questa direzione
   come parametro di configurazione (`PUMP_MODE_FILL` vs `PUMP_MODE_DRAIN`), non
   hardcoded, perché è l'unico punto realmente ambiguo del progetto.]

### 4.3 Comando manuale

Sia da web sia da email, i comandi supportati sono:
- `PUMP ON` — forza pompa accesa, entra in modalità MANUAL
- `PUMP OFF` — forza pompa spenta, entra in modalità MANUAL
- `PUMP AUTO` — torna in modalità automatica (AgBot-driven)
- `STATUS` — richiede resoconto (vedi 4.4), non cambia stato

Ogni comando manuale via email deve generare una risposta email di confronto (vedi 4.4)
SEMPRE, anche se il comando non è valido/non riconosciuto (in tal caso: spiegare cosa
non ha capito e quali comandi sono validi).

### 4.4 Resoconto (risposta a comandi email e endpoint web)

Contenuto minimo del resoconto:
- Stato attuale pompa (ON/OFF) e modalità (AUTO/MANUAL)
- Ultimo evento AgBot ricevuto (data/ora, tipo soglia) o "nessun evento ricevuto da
  X ore/giorni"
- Stato connessione WiFi (sempre ON se sta rispondendo, ma include RSSI per diagnostica)
- Eventuali errori attivi (es. "email AgBot non interpretata alle ore...", "watchdog
  fail-safe attivato alle ore...")
- Uptime del PLC

---

## 5. Fail-safe — sezione critica

> **AGGIORNAMENTO**: questa sezione è stata invertita rispetto alla prima stesura del
> documento, dopo decisione esplicita e confermata del proprietario (Andrei). Il
> principio precedente ("pompa libera come se il PLC non ci fosse", relè su NC) è
> **superato e non va implementato**. Il principio attuale è quello descritto sotto:
> in qualsiasi condizione di dubbio, guasto, o mancanza di dati, **la pompa resta o va
> spenta**. Meglio fermare la pompa (nessun riempimento/prelievo automatico finché il
> problema non è risolto) che rischiare un funzionamento non controllato.

### 5.1 Principio: "default sicuro = pompa spenta"

Se il PLC perde il segnale (WiFi, o non riceve aggiornamenti validi da AgBot) per un
tempo N, va in errore, crasha, si riavvia, o semplicemente non ha ancora ricevuto un
comando esplicito di accensione, la pompa deve essere **spenta**. La pompa può essere
accesa **solo quando il PLC è vivo, sano, e la comanda attivamente accesa** (via logica
AUTO da evento AgBot valido, o via comando MANUAL esplicito).

**Implicazione accettata e confermata dal proprietario**: un guasto del PLC, una
perdita di WiFi prolungata, o un blocco dati da AgBot lasciano la cisterna senza
riempimento/prelievo automatico finché il problema non viene risolto. Questo è
intenzionale — la priorità è evitare che la pompa lavori senza supervisione affidabile
(es. a secco, o in overflow) piuttosto che garantire continuità di funzionamento.

**Implementazione hardware**: il relè CH1 deve essere cablato sul contatto **NO**
(Normally Open). Significato pratico:
- Relè NON eccitato (riposo — incluso il caso di PLC spento, in crash, senza
  alimentazione, o appena dopo un boot prima che lo stato sia stato determinato) →
  contatto NO aperto → circuito pompa **interrotto** (pompa spenta, stato sicuro di
  default).
- Relè eccitato (PLC vivo e comanda esplicitamente "pompa ON") → contatto NO chiuso →
  circuito pompa **passante** (pompa alimentata).

Questo è il cablaggio relè "intuitivo" standard (a differenza della versione precedente
di questo documento che richiedeva NC) — un PLC morto o senza alimentazione lascia
semplicemente il relè a riposo, e a riposo il circuito è aperto.

Claude Code: nel codice, la funzione che mappa "stato logico pompa" a "stato GPIO relè"
deve essere centralizzata in un'unica funzione in `pump_controller.cpp` con un commento
esplicito sul comportamento, così resta chiaro a colpo d'occhio anche in futuro.
Esempio di interfaccia:

```cpp
// pump_controller.h
// IMPORTANTE: il relè CH1 è cablato sul contatto NO.
// setPumpAllowed(false) -> relay NON eccitato -> GPIO LOW  -> pompa spenta (default fail-safe e di boot)
// setPumpAllowed(true)  -> relay eccitato      -> GPIO HIGH -> pompa accesa (richiede comando attivo e valido)
// Il default a ogni boot, prima che AUTO/MANUAL stabiliscano uno stato, è SEMPRE false.
void setPumpAllowed(bool allowed);
bool isPumpAllowed();
```

### 5.2 Watchdog software

Oltre al fail-safe hardware (NO — pompa spenta di riposo), implementare un watchdog
software:
- Timer che si resetta a ogni evento AgBot valido ricevuto E interpretato correttamente.
- Se il timer supera una soglia configurabile (default proposto: 24 ore — un sensore
  AgBot tipicamente manda letture periodiche, ma il valore esatto va confermato/
  adattato in base alla frequenza reale delle email AgBot osservata in produzione),
  il sistema:
  1. Va in stato `STALE_DATA`
  2. Chiama `setPumpAllowed(false)` — forza lo stato sicuro (pompa spenta), anche se
     era accesa in AUTO o in MANUAL fino a un istante prima
  3. Accende allarme visivo (LED ambra fisso) e acustico (beep periodico, non continuo
     — un buzzer continuo per ore è inutile e fastidioso, va bene un beep ogni N minuti
     o solo all'ingresso nello stato di errore)
  4. Tenta di inviare un'email di allarme al proprietario, se la connessione email
     funziona; se anche quella fallisce, l'allarme locale (LED+buzzer) resta l'unica
     notifica, il che è accettabile perché il fail-safe hardware ha già messo in
     sicurezza la pompa.
- Analogamente, watchdog hardware ESP32 (`esp_task_wdt`) per crash/freeze software:
  se il loop principale non "respira" per N secondi, reset automatico del PLC. Durante
  il reset, l'assenza di alimentazione al relè lo riporta comunque a riposo (pompa
  spenta) indipendentemente dal software. Dopo il reset, il sistema deve ripartire
  SEMPRE con `setPumpAllowed(false)` come stato iniziale e in modalità AUTO — non deve
  mai ripartire automaticamente in MANUAL con la pompa accesa solo perché lo era prima
  del crash. Riaccendere (se le condizioni AUTO lo richiedono, o se il proprietario
  rimanda un comando MANUAL) avviene solo dopo che il sistema ha verificato di essere
  di nuovo sano (WiFi ok, e se serve un primo evento AgBot valido).

### 5.3 Casi limite da gestire esplicitamente

- **Boot iniziale**: prima ancora di connettersi al WiFi o leggere qualsiasi email, lo
  stato di partenza è `setPumpAllowed(false)`. Non esiste un momento in cui la pompa
  possa accendersi "per default" o "perché non si sa ancora".
- **Perdita WiFi durante funzionamento normale**: se la pompa era accesa (AUTO o
  MANUAL) e il WiFi cade, NON spegnere istantaneamente al primo drop (sarebbe troppo
  fragile su una rete domestica/rurale che può avere micro-interruzioni) — applicare
  comunque la soglia del watchdog di sezione 5.2. Ma una volta scattata la soglia,
  spegnere e restare spenti finché non torna sano.
- **Comando MANUAL "PUMP ON" ricevuto mentre il sistema è già in STALE_DATA**: il
  comando manuale NON deve poter forzare l'accensione mentre il watchdog è scattato.
  In questo caso rispondere (via email/web) con un resoconto che spiega che il comando
  è stato rifiutato per stato di errore attivo, non eseguirlo silenziosamente e non
  fingere che sia stato eseguito.

### 5.4 Cosa NON fare

- Non implementare nessuna logica che, in mancanza di dati o in condizioni dubbie,
  forzi l'accensione della pompa "per non perdere tempo" o "perché probabilmente va
  bene". In ogni ambiguità, il default è spento.
- Non ripristinare automaticamente uno stato MANUAL "ON" dopo un riavvio/crash.

---

## 6. WiFi e connettività

- Configurazione WiFi locale (STA mode, si connette alla rete WiFi esistente — non AP).
  Credenziali tramite NVS/provisioning (vedi 3.2), non hardcoded.
- Riconnessione automatica con backoff in caso di perdita WiFi (libreria `WiFi.h`
  standard ESP32 + gestione eventi `WiFi.onEvent`).
- Durante la disconnessione WiFi, il watchdog di sezione 5.2 continua a contare: se il
  WiFi resta giù oltre la soglia, si entra comunque in `STALE_DATA` (il fail-safe non
  dipende dal "perché" non arrivano dati, solo dal fatto che non arrivano).
- IP statico (o DHCP reservation lato router) raccomandato per la dashboard web, così
  l'indirizzo non cambia e Andrei può salvarlo come bookmark/widget sul telefono.

---

## 7. Web server locale (dashboard)

- Server HTTP leggero (libreria `ESPAsyncWebServer` raccomandata per non bloccare il
  loop principale durante le richieste).
- Pagina singola, mobile-friendly (Andrei la userà da telefono), con:
  - Stato pompa attuale (ON/OFF) ben visibile, colore verde/rosso
  - Modalità (AUTO/MANUAL)
  - Pulsanti: ON manuale, OFF manuale, torna AUTO
  - Ultimo evento AgBot + timestamp
  - Stato connessione, uptime, eventuali errori attivi
  - Storico ultimi N eventi (log semplice in RAM o su flash, non serve un DB)
- Endpoint JSON (`/api/status`) per eventuale integrazione futura con Zeus Farm App o
  altri sistemi — costa pochissimo aggiungerlo ora e apre la porta a un monitoraggio
  centralizzato più avanti.
- Autenticazione: almeno una password semplice (HTTP Basic Auth) sulla dashboard, dato
  che sarà raggiungibile su LAN che potenzialmente ha altri dispositivi. Non serve nulla
  di sofisticato, ma "nessuna autenticazione" su un controllo pompa non va bene.

---

## 8. Allarmi (buzzer + RGB LED)

Proposta di codifica stati (Claude Code può raffinare, ma serve uno standard scritto da
qualche parte nel codice, non implicito):

| Stato                      | LED (GP38)        | Buzzer (GP21)                  |
|-----------------------------|--------------------|----------------------------------|
| Normale, AUTO, pompa OFF    | Verde fisso        | Silenzioso |
| Normale, AUTO, pompa ON     | Blu fisso          | Silenzioso |
| MANUAL override attivo      | Blu lampeggiante   | Silenzioso |
| Email AgBot non interpretata| Giallo lampeggiante| Beep singolo all'evento |
| STALE_DATA (watchdog)        | Ambra fisso        | Beep ogni N minuti — pompa forzata SPENTA (vedi 5.2) |
| Errore WiFi (riconnessione)  | Viola lampeggiante | Silenzioso (non è ancora critico) |
| Boot/avvio                   | Bianco breve fade  | Beep di conferma boot |

---

## 9. Task di implementazione (ordine consigliato)

1. **Setup base PlatformIO**, blink LED RGB su GP38, test relè CH1 manuale via Serial —
   verifica hardware prima di tutto il resto.
2. **pump_controller**: implementa `setPumpAllowed()`/`isPumpAllowed()` con la logica
   NO di sezione 5.1 (default sempre `false` al boot), testabile da Serial Monitor.
3. **WiFi STA + provisioning NVS** (o config.h provvisorio con TODO).
4. **web_server**: dashboard base con stato e pulsanti manuali, collegata a
   pump_controller. Questo dà ad Andrei un controllo manuale funzionante già a metà
   progetto, indipendentemente dal resto.
5. **system_health / watchdog**: timer STALE_DATA + esp_task_wdt. Fail-safe testabile
   anche prima di avere l'email funzionante (basta accendere manualmente la pompa via
   web, non "nutrire" il watchdog, e verificare che dopo la soglia configurata la
   pompa si spenga forzatamente e resti spenta).
6. **alarm_io**: buzzer + LED secondo tabella sezione 8.
7. **agbot_email_parser**: IMAP read-only. ATTENZIONE: prima di scrivere il parser
   definitivo, serve un esempio REALE di email AgBot (subject + corpo) per calibrare
   il pattern matching — finché non c'è, scrivere il parser come stub con TODO chiaro
   e un test con email finte ragionevoli, in modo da non bloccare il resto.
8. **manual_command_email**: IMAP per comandi + SMTP per risposte/resoconti.
9. **ntp_time**: sync orario, necessario perché i timestamp di log/email/watchdog siano
   coerenti e leggibili nel resoconto.
10. Test integrato end-to-end, poi cablaggio fisico pompa (con verifica NC come da
    sezione 2.4).

---

## 10. Domande aperte da chiarire con Andrei prima/durante l'implementazione

- Direzione pompa: riempimento o prelievo cisterna? (sezione 4.2 — necessario per
  PUMP_MODE_FILL vs PUMP_MODE_DRAIN)
- Dominio/mittente email AgBot reale, e un esempio di subject/corpo di un'email vera
  di notifica soglia, per calibrare il parser (sezione 4.2/9.7).
- Soglia watchdog STALE_DATA: 24 ore è una proposta di default, va confermata in base
  a quanto spesso AgBot manda email in condizioni normali.
- Durata default modalità MANUAL prima di tornare AUTO (proposta: 6 ore, o "fino a
  prossimo evento AgBot", da decidere).
- **Provider email — DECISO**: Gmail con app password è confermato funzionante (le app
  password restano un'eccezione esplicitamente supportata da Google anche dopo la
  chiusura della basic authentication classica per IMAP/SMTP/POP del marzo 2025; OAuth2
  interattivo non è praticabile su un ESP32 e non serve). Richiede 2FA attivo
  sull'account + generazione di una app password dedicata (non la password normale).
  **Alternativa più solida per un progetto pensato per durare**: Fastmail, provider a
  pagamento IMAP/SMTP-first con app password native stabili da anni, nessun segnale di
  deprecation. **Da evitare**: Microsoft 365/Outlook — Microsoft ha annunciato la
  chiusura di SMTP AUTH con basic authentication (quindi anche le app password) entro
  fine 2026, è la direzione opposta a quella di cui questo progetto ha bisogno.
  Claude Code: implementare il client IMAP/SMTP in modo agnostico rispetto al provider
  (host/porta/credenziali configurabili, nessuna logica specifica Gmail-only), così
  passare a Fastmail o altro in futuro è solo un cambio di configurazione.
