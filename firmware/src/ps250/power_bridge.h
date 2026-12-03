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
//   aggiornamento:  firmware nuovo in caricamento o in verifica (anello a lampeggio lento)
//   installazione:  attesa d'installazione, installazione o firmware in prova (3 lampi e pausa)
void pb_task(bool aggiornamento, bool installazione);

// Firmware nuovo in prova (non ancora confermato): le accensioni della BC250 restano in attesa,
// perche' se il firmware non andasse bene il ritorno a quello di prima riavvia il Pico e
// toglierebbe la corrente alla BC250. Sbloccate, partono le accensioni rimaste in attesa.
void pb_blocca_accensione(bool bloccata);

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
bool pb_macchina_accesa();
uint32_t pb_ms_da_accensione();
uint32_t pb_ms_da_spegnimento();

#endif // PB_POWER_BRIDGE_H
