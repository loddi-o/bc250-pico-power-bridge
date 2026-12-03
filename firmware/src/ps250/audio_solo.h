//
// PS250 - modalita' solo audio dentro DS5-Linux-Bridge (logica in modalita_audio.h).
//
// Ingresso: a modalita' attiva il callback Bluetooth passa per audio_solo_on_bt_data(), che rende
// neutro il report del pad e chiama on_bt_data() invariata. A modalita' spenta il callback e'
// on_bt_data() come in DS5-Linux-Bridge: il percorso dell'input non ha un'istruzione in piu'.
// Uscita: per lo slot della modalita' state_get() manda una riga preparata qui (stato dell'host con
// luce, vibrazione, grilletti, LED e microfono sostituiti): cambia solo un puntatore in una tabella.
//

#ifndef PS250_AUDIO_SOLO_H
#define PS250_AUDIO_SOLO_H

#include <cstdint>

#include "protocollo.h"

// Nel ciclo principale (ps250_task).
void audio_solo_task();

// Comandi dell'app. Restituiscono un ErrorePs250.
uint8_t audio_solo_entra();
uint8_t audio_solo_esci();
uint8_t audio_solo_imposta(const ImpostazioniAudioSolo &imp);
void audio_solo_leggi(AudioSoloPs250 &out);

// Il report di quello slot verso l'host e' neutro (anche in attesa del rilascio dei tasti).
bool audio_solo_input_neutro(uint8_t slot);

// Tasti grezzi del pad in modalita' solo audio (per le combinazioni della PS250).
void audio_solo_tasti_grezzi(uint8_t &l2, uint8_t &r2, uint8_t &b8, uint8_t &b9);

// Eventi Bluetooth (dal power bridge): ogni connessione o disconnessione chiude la modalita'.
void audio_solo_controller_connesso(uint8_t slot);
void audio_solo_controller_disconnesso(uint8_t slot);

// Macchina spenta, aggiornamento, ecc.: chiude subito.
void audio_solo_interrompi(const char *motivo);

#endif // PS250_AUDIO_SOLO_H
