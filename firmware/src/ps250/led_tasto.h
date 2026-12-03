//
// Anello LED del tasto (GP12, attivo basso) in PWM hardware a 1 kHz.
// Gli effetti sono in led_effetti.h (logica pura). La CPU aggiorna solo il livello
// ogni T_LED_AGGIORNAMENTO_MS: il resto lo fa la periferica PWM.
//

#ifndef PB_LED_TASTO_H
#define PB_LED_TASTO_H

#include <cstdint>
#include "led_effetti.h"

// GP12 alto (LED spento) il prima possibile all'avvio, come GPIO semplice.
void led_tasto_init_precoce();

// Passa al PWM, partendo spento. Da chiamare in pb_init().
void led_tasto_init();

// A ogni giro del ciclo principale; lavora solo ogni T_LED_AGGIORNAMENTO_MS.
// Restituisce il modo mostrato.
ModoLed led_tasto_task(uint32_t ora_ms, bool accesa, bool ricerca_forzata, uint32_t ms_da_accensione,
                       uint32_t ms_da_spegnimento, bool avviso, bool aggiornamento);

// Luminosita' fissa, scritta subito nel PWM. Serve prima dell'installazione di un firmware:
// con gli interrupt spenti la CPU non aggiorna piu' l'anello, ma il PWM continua da solo.
void led_tasto_fisso(uint16_t permille);

#endif // PB_LED_TASTO_H
