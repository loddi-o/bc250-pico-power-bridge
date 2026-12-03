//
// Le funzioni con cui il codice PS250 parla con DS5-Linux-Bridge (Bluetooth, USB, wake).
// Implementazione: pb_dongle_dlb.cpp. Tutto gira sul core 0, nel ciclo principale.
//

#ifndef PB_DONGLE_H
#define PB_DONGLE_H

#include <cstdint>

// Slot (connessioni contemporanee) compilati: MULTI_SLOT_COUNT di DS5-Linux-Bridge.
uint8_t pb_slot_max();

// Controller connessi adesso, e se uno slot e' occupato.
int pb_pad_connessi();
bool pb_pad_connesso(uint8_t slot);

// Connessione o abbinamento Bluetooth in corso (in quei momenti niente scritture in flash).
bool pb_setup_bt();

// Il chip Bluetooth e' acceso e BTstack funziona (HCI_STATE_WORKING).
bool pb_bt_pronto();

// Abbinamento: finestra di 30 s di DS5-Linux-Bridge. Con un solo controller ammesso quello
// connesso viene prima disconnesso (abbinamento conservato).
void pb_avvia_abbinamento();
bool pb_finestra_abbinamento();

// Disconnette tutti i controller: il DualSense si spegne, gli abbinamenti restano.
void pb_disconnetti_tutti();

// Spegne il DualSense di uno slot (come tenere premuto PS); l'abbinamento resta.
void pb_spegni_pad(uint8_t slot);

// Riavvio forzato: mentre e' attivo DS5-Linux-Bridge non spegne i controller quando l'USB
// dell'host resta sospeso (la BC250 e' senza corrente per qualche secondo).
void pb_trattieni_pad(bool attivo);

// Byte del report gia' ricevuto che servono alle combinazioni (copia dal buffer globale,
// nessun accesso al percorso degli input).
void pb_leggi_tasti_pad(uint8_t slot, uint8_t &l2, uint8_t &r2, uint8_t &b8, uint8_t &b9);

#endif // PB_DONGLE_H
