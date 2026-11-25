#include "alarm_io.h"
#include "system_health.h"
#include "pump_controller.h"
#include "pins.h"
#include <FastLED.h>
#include <Arduino.h>

// ---------------------------------------------------------------------------
// Tabella stati LED + buzzer (da spec sezione 8)
//
// Stato                        LED (GP38)         Buzzer (GP21)
// -------------------------------------------------------------------
// BOOT                         bianco tenue        beep doppio ascendente
// AUTO, pompa OFF              verde fisso          silenzioso
// AUTO, pompa ON               blu fisso            silenzioso
// MANUAL override              blu lampeggiante     silenzioso
// AgBot parse error (overlay)  giallo lampeggiante  beep singolo all'evento
// STALE_DATA                   ambra fisso          beep ogni 5 minuti
// WIFI_RECONNECTING            viola lampeggiante   silenzioso
// Email ricevuta (overlay)     ciano lampeggiante 1.5s
// WiFi connesso (overlay)      ciano fisso 2s
// ---------------------------------------------------------------------------

#define LED_COUNT        1
#define LED_BRIGHTNESS   55     // 0–255, abbastanza visibile senza abbagliare
#define BLINK_FAST_MS    400    // blinking MANUAL e WIFI
#define STALE_BEEP_MS    (5UL * 60UL * 1000UL)  // beep ogni 5 minuti in STALE_DATA
#define WIFI_BEEP_MS     (60UL * 1000UL)        // doppio beep ogni 60s senza connessione

static CRGB     _leds[LED_COUNT];
static uint32_t _lastBlink     = 0;
static bool     _blinkState    = false;
static uint32_t _lastStaleBeep = 0;
static uint32_t _lastWifiBeep  = 0;

// Colori (GRB internamente ma CRGB li gestisce come RGB)
static const CRGB COLOR_OFF   = CRGB::Black;
static const CRGB COLOR_GREEN = CRGB(0, 200, 0);
static const CRGB COLOR_BLUE  = CRGB(0, 80, 255);
static const CRGB COLOR_WHITE = CRGB(60, 60, 60);    // bianco tenue per boot
static const CRGB COLOR_AMBER = CRGB(255, 80, 0);
static const CRGB COLOR_YELL  = CRGB(220, 180, 0);
static const CRGB COLOR_PURP  = CRGB(140, 0, 200);
static const CRGB COLOR_CYAN  = CRGB(0, 220, 220);

// Overlay temporaneo (email ricevuta / WiFi connesso): ha priorità su tutti
// gli stati finché millis() < _overlayUntil. _overlayBlink: lampeggia o fisso.
static uint32_t _overlayUntil = 0;
static CRGB     _overlayColor = CRGB::Black;
static bool     _overlayBlink = false;

static void setLed(CRGB color) {
    _leds[0] = color;
    FastLED.show();
}

static void beep(int freqHz, int durationMs) {
    tone(PIN_BUZZER, freqHz, durationMs);
}

// ---------------------------------------------------------------------------

void alarmIoInit() {
    FastLED.addLeds<WS2812, PIN_LED_RGB, GRB>(_leds, LED_COUNT);
    FastLED.setBrightness(LED_BRIGHTNESS);
    pinMode(PIN_BUZZER, OUTPUT);
    setLed(COLOR_OFF);
}

void beepBoot() {
    beep(1000, 120);
    delay(100);
    beep(1600, 180);
}

void beepSingle() {
    beep(1500, 80);
}

void ledFlashEmail() {
    _overlayColor = COLOR_CYAN;
    _overlayBlink = true;
    _overlayUntil = millis() + 1500;
}

void ledFlashWifiOk() {
    _overlayColor = COLOR_CYAN;
    _overlayBlink = false;
    _overlayUntil = millis() + 2000;
}

void alarmIoUpdate() {
    SystemState state  = getSystemState();
    if (isWifiDown()) state = STATE_WIFI_RECONNECTING;   // 2.0.0: no WiFi is a flag, not a mode
    bool        pumpOn = isPumpAllowed();
    uint32_t    now    = millis();

    // Overlay temporaneo (email / WiFi appena connesso): priorità massima
    if (now < _overlayUntil) {
        if (_overlayBlink) {
            if (now - _lastBlink > 200) {
                _blinkState = !_blinkState;
                _lastBlink  = now;
                setLed(_blinkState ? _overlayColor : COLOR_OFF);
            }
        } else {
            setLed(_overlayColor);
        }
        return;
    }

    // Overlay: AgBot parse error sovrascrive AUTO con giallo lampeggiante
    if (state == STATE_AUTO && hasAgbotParseError()) {
        if (now - _lastBlink > BLINK_FAST_MS) {
            _blinkState = !_blinkState;
            _lastBlink  = now;
            setLed(_blinkState ? COLOR_YELL : COLOR_OFF);
        }
        return;
    }

    switch (state) {
        case STATE_BOOTING:
            setLed(COLOR_WHITE);
            break;

        case STATE_AUTO:
            setLed(pumpOn ? COLOR_BLUE : COLOR_GREEN);
            break;

        case STATE_MANUAL:
            if (now - _lastBlink > BLINK_FAST_MS) {
                _blinkState = !_blinkState;
                _lastBlink  = now;
                setLed(_blinkState ? COLOR_BLUE : COLOR_OFF);
            }
            break;

        case STATE_STALE_DATA:
            setLed(COLOR_AMBER);
            // Beep ogni 5 minuti — non continuo per non essere fastidioso
            if (now - _lastStaleBeep > STALE_BEEP_MS) {
                _lastStaleBeep = now;
                beep(800, 200);
            }
            break;

        case STATE_WIFI_RECONNECTING:
            if (now - _lastBlink > BLINK_FAST_MS) {
                _blinkState = !_blinkState;
                _lastBlink  = now;
                setLed(_blinkState ? COLOR_PURP : COLOR_OFF);
            }
            // Feedback sonoro: doppio beep basso ogni 60s finché la
            // connessione manca (vale anche in AP provisioning).
            if (now - _lastWifiBeep > WIFI_BEEP_MS) {
                _lastWifiBeep = now;
                beep(600, 120);
                delay(160);
                beep(600, 120);
            }
            break;
    }
}
