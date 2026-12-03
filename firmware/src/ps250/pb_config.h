//
// PS250 - piedinatura, soglie e tempi.
// Tutti i tempi sono in millisecondi. Cambiali qui, non nel codice.
//

#ifndef PB_CONFIG_H
#define PB_CONFIG_H

#include <cstdint>

// --- Piedinatura (Pico 2 W) ------------------------------------------------
constexpr unsigned PIN_PS_ON     = 8;   // uscita: LED del PC817 su PS_ON. Alto = alimentatore acceso
constexpr unsigned PIN_SENSORE   = 26;  // ingresso: pin 9 del TPMS1 via 1 kOhm. Alto = BC250 accesa
constexpr unsigned PIN_TASTO     = 10;  // ingresso: tasto momentaneo verso GND. Premuto = 0
constexpr unsigned PIN_LED_TASTO = 12;  // uscita PWM: anello LED del tasto, ATTIVO BASSO
constexpr unsigned PIN_UART_LOG  = 0;   // UART0 TX: log a 115200 baud (lo stesso di DS5-Linux-Bridge)

// 1 = pull-down interno su GP26. Metti 0 se hai montato la 4,7 kOhm esterna
// verso massa (erratum E9 dei primi RP2350).
#define PB_PULLDOWN_INTERNO 1

// GP26 (ADC0): sopra questa tensione la BC250 e' accesa (pin 9 del TPMS1 = 3,3 V).
constexpr uint32_t SOGLIA_SENSORE_MV = 1600;

// --- Tasto -----------------------------------------------------------------
constexpr uint32_t T_ANTIRIMBALZO_MS = 30;    // stato stabile per almeno questo tempo
constexpr uint32_t T_CLICK_MAX_MS    = 1000;  // pressione piu' corta = click
constexpr uint32_t T_DOPPIO_MS       = 400;   // massimo fra primo rilascio e seconda pressione
constexpr uint32_t T_LUNGA_MS        = 4000;  // tenuto premuto = spegnimento forzato

// --- Alimentazione ---------------------------------------------------------
constexpr uint32_t T_TIMEOUT_ACCENSIONE_MS = 10000; // GP26 deve salire entro questo tempo
constexpr uint32_t T_SPEGNIMENTO_MS        = 3000;  // GP26 basso per questo tempo = BC250 spenta
constexpr uint32_t T_PAUSA_MS              = 15000; // dopo lo spegnimento: tasto ignorato
constexpr uint32_t T_SPENTA_MIN_MS         = 3000;  // minimo con PS_ON rilasciato prima di riaccendere
constexpr uint32_t T_LETTURA_SENSORE_MS    = 100;   // periodo di lettura di GP26

// --- Anello LED del tasto (comportamento fisso) ----------------------------
constexpr uint32_t T_BOOTING_MS           = 20000; // respiro per i primi 20 s dopo un'accensione, poi fisso
constexpr uint32_t T_LED_AGGIORNAMENTO_MS = 10;    // ogni quanto si aggiorna il livello PWM

// --- Combinazioni sul DualSense (lette dal report, ogni T_LETTURA_PAD_MS) -----
constexpr uint32_t T_LETTURA_PAD_MS    = 20;    // lettura del buffer del report (fuori dal percorso degli input)
constexpr uint32_t T_COMBO_MS          = 5000;  // Create+Options+L1+R1 = spegnimento, Create+Options+L2+R2 = riavvio
constexpr uint32_t T_COMBO_AVVISO_MS   = 2000;  // da qui l'anello lampeggia veloce: si fa in tempo a mollare
constexpr uint32_t T_COMBO_PAD_OFF_MS  = 1500;  // PS + Options = spegni solo quel DualSense
constexpr uint8_t  SOGLIA_GRILLETTO    = 240;   // L2/R2 "a fondo" (0..255)
constexpr uint32_t T_RIAVVIO_SPENTO_MS = 5000;  // riavvio forzato: alimentatore spento per 5 s

// --- Tasto BOOTSEL del Pico (letto solo senza controller connessi) ---------
constexpr uint32_t T_BOOTSEL_LETTURA_MS = 100;  // periodo di lettura (ogni lettura ferma il core 1 per pochi us)
constexpr uint32_t T_BOOTSEL_SERIE_MS   = 600;  // massimo fra un rilascio e la pressione successiva

// --- Servizio USB, salvataggio e aggiornamento -------------------------------
constexpr uint32_t T_SALVATAGGIO_ATTESA_MS   = 2000;  // da quando le modifiche si fermano a quando si scrive
constexpr uint32_t T_SALVATAGGIO_RIPROVA_MS  = 10000; // dopo una scrittura fallita
constexpr uint32_t T_INSTALLA_DOPO_SPENTA_MS = 10000; // installazione: GP8 basso e GP26 basso da almeno 10 s
constexpr uint32_t T_CONFERMA_MIN_MS         = 5000;  // firmware in prova: conferma alla prima richiesta di accensione
constexpr uint32_t T_CONFERMA_MS             = 15000; // firmware in prova: conferma da solo se sano da 15 s
constexpr uint32_t T_CONFERMA_MAX_MS         = 90000; // non confermato entro 90 s: torna il firmware di prima
constexpr uint32_t T_BOOTSEL_HOST_MS         = 1000;  // flag BOOTSEL: host USB attivo da almeno 1 s
constexpr uint32_t T_RSSI_MS                 = 2000;  // RSSI chiesto al chip al massimo ogni 2 s
constexpr uint32_t T_HEAP_MS                 = 10000; // misura dell'heap libero (solo con l'app aperta)

#endif // PB_CONFIG_H
