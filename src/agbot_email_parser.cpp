#include "agbot_email_parser.h"
#include "system_health.h"
#include "pump_controller.h"
#include "ntp_time.h"
#include "config.h"
#include <Arduino.h>

// =============================================================================
// TODO Task 7: implementare IMAP polling e parsing email AgBot
//
// Passi da implementare:
//   1. Includere ESP_Mail_Client.h e configurare IMAPSession con
//      EMAIL_IMAP_HOST, EMAIL_IMAP_PORT, EMAIL_ADDRESS, EMAIL_APP_PASSWORD
//   2. Cercare email non lette con From contenente AGBOT_SENDER_DOMAIN
//   3. Per ogni email trovata, chiamare parseAgbotEmail(subject, body)
//   4. Se parseAgbotEmail restituisce un livello valido:
//        - PUMP_MODE_FILL:  AGBOT_LEVEL_LOW → pompa ON, AGBOT_LEVEL_HIGH → pompa OFF
//        - PUMP_MODE_DRAIN: AGBOT_LEVEL_HIGH → pompa ON, AGBOT_LEVEL_LOW → pompa OFF
//        - Chiamare recordAgbotEvent(timestamp)
//        - Loggare l'evento
//   5. Se parseAgbotEmail fallisce (formato non riconosciuto):
//        - setAgbotParseError(true)
//        - addLogEntry("AgBot: email non interpretata — intervento manuale necessario")
//        - NON eseguire nessuna azione sulla pompa
//   6. Marcare le email come lette (non cancellare, solo marcare)
//
// IMPORTANTE: il formato email AgBot non è ancora noto — attendere sample reale
// da Andrei prima di implementare parseAgbotEmail().
// =============================================================================

void agbotEmailCheck() {
    // STUB: non fa nulla finché non abbiamo il sample email
    // Il sistema funziona normalmente via web dashboard e MANUAL override
    Serial.println("[AgBot] TODO: IMAP polling non ancora implementato (Task 7)");
}
