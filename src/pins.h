#pragma once

// Waveshare ESP32-S3-Relay-6CH — pinout confermato da datasheet/wiki ufficiale
// NON modificare senza verifica fisica sul datasheet

#define PIN_RELAY_CH1  1    // GP1  — POMPA (cablare su contatto NO)
#define PIN_RELAY_CH2  2    // GP2  — RIDONDANZA POMPA: sempre insieme a CH1 (serie consigliata)
#define PIN_RELAY_CH3  41   // GP41 — libero
#define PIN_RELAY_CH4  42   // GP42 — libero
#define PIN_RELAY_CH5  45   // GP45 — libero
#define PIN_RELAY_CH6  46   // GP46 — libero (strapping pin ESP32-S3: deve essere LOW
                            //   durante il boot; safe come output dopo l'avvio)
#define PIN_BUZZER     21   // GP21 — buzzer passivo (controllo PWM/tone)
#define PIN_LED_RGB    38   // GP38 — WS2812 RGB LED, 1 LED, ordine colori GRB
