//
// PS250 - aggiornamento del firmware senza premere BOOTSEL.
//
// Due strade:
//   1. Aggiornamento dall'app via USB: l'app carica il firmware nuovo nello slot libero (A/B, vedi
//      aggiornamento.cpp) a blocchi da 4 KB, solo con nessun controller connesso; il Pico verifica
//      lo SHA-256 e lo installa da solo quando la BC250 e' spenta da almeno 10 s. Il firmware
//      nuovo parte in prova e si conferma da solo; se non ci riesce torna quello di prima.
//      Configurazione e abbinamenti restano.
//   2. Flag "modalita' aggiornamento al prossimo collegamento": con il flag armato il Pico entra
//      nel bootloader (chiavetta RP2350) appena un computer lo enumera mentre la BC250 e'
//      spenta, cioe' quando il cavo USB viene spostato su un altro PC.
//
// Le funzioni chiamate dal servizio USB sono veloci: niente flash, niente attese. Il lavoro
// pesante (scrittura, verifica, installazione) lo fa aggiornamento_task() nel ciclo principale.
//

#ifndef PS250_AGGIORNAMENTO_H
#define PS250_AGGIORNAMENTO_H

#include <cstdint>

#include "protocollo.h"

// In ps250_init(): partizioni, slot in esecuzione, firmware in prova o appena tornato indietro.
void aggiornamento_init();

// Nel ciclo principale.
void aggiornamento_task();

// --- servizio USB: restituiscono ERR_NESSUNO o il motivo del rifiuto -----------
uint8_t aggiornamento_inizia(uint32_t dimensione, const uint8_t sha256[32]);
// Controlla un blocco prima che arrivino i dati e indica dove riceverli.
uint8_t aggiornamento_prepara_blocco(uint16_t indice, uint16_t lunghezza, uint8_t **destinazione);
// Dati del blocco arrivati: il ciclo principale lo scrive in flash.
uint8_t aggiornamento_blocco_ricevuto(uint16_t indice, uint16_t lunghezza);
uint8_t aggiornamento_fine();
void aggiornamento_annulla();
uint8_t aggiornamento_installa_ora();
uint8_t aggiornamento_torna_precedente();
uint8_t aggiornamento_bootsel_ora();
void aggiornamento_imposta_flag(bool armato);

// --- stato ------------------------------------------------------------------------
bool aggiornamento_flag_armato();
bool aggiornamento_in_corso();          // caricamento o verifica (anello a 1 Hz)
bool aggiornamento_installazione_in_vista(); // attesa, installazione, prova (anello a 3 lampi)
uint8_t aggiornamento_stato();          // StatoCaricamento
void aggiornamento_leggi(CaricamentoPs250 *out);
void aggiornamento_leggi_slot(SlotPs250 *out);
uint32_t aggiornamento_capacita();      // dimensione massima di un firmware (0 = non disponibile)
bool aggiornamento_ab();                // slot A/B riconosciuti

#endif // PS250_AGGIORNAMENTO_H
