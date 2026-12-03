//
// Power bridge BC250: tasto, sensore, PS_ON, anello LED e combinazioni sul DualSense.
// Gira sul core 0 dentro il ciclo principale, senza attese bloccanti.
//

#ifndef PB_POWER_BRIDGE_H
#define PB_POWER_BRIDGE_H

#include <cstdint>

#include "alimentazione.h"
#include "led_effetti.h"

// Primissima cosa in main(), prima dell'overclock: GP12 alto (anello spento) e avvio sicuro
// di GP8 (se la BC250 e' gia' accesa, GP8 torna subito alto).
void pb_init_precoce();

// Dopo l'inizializzazione di Bluetooth e audio.
void pb_init();

// A ogni giro del ciclo principale (core 0). Non blocca mai.
//   aggiornamento: firmware nuovo in caricamento o in installazione (anello a lampeggio lento)
void pb_task(bool aggiornamento);

// Chiamate da bt.cpp. nuovo = abbinamento appena riuscito (non una riconnessione con PS).
void pb_controller_connesso(uint8_t slot, const uint8_t mac[6], bool nuovo);
void pb_controller_disconnesso(uint8_t slot, uint8_t motivo);

// Stato per il servizio USB e per le decisioni su flash e aggiornamento.
StatoMacchina pb_stato();
bool pb_gp8();
bool pb_sensore_alto();
uint16_t pb_sensore_mv();
ModoLed pb_modo_led();
bool pb_avviso_combinazione();
bool pb_accensione_in_attesa();
uint32_t pb_ms_da_accensione();
uint32_t pb_ms_da_spegnimento();

#endif // PB_POWER_BRIDGE_H
