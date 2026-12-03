//
// PS250 - decisioni su salvataggio, aggiornamento e flash (logica pura, testabile sul PC).
//
// Regola di fondo: una scrittura in flash ferma il Pico per circa 50 ms (core 1 parcheggiato,
// interrupt spenti). Con un controller connesso sarebbe uno scatto dei comandi e un buco
// nell'audio, quindi in flash si scrive solo quando nessun controller e' connesso.
//

#ifndef PS250_POLITICHE_H
#define PS250_POLITICHE_H

#include <cstdint>

#include "alimentazione.h"

// La BC250 e' spenta: alimentatore in standby (SPENTA o PAUSA) e GP26 basso.
bool macchina_spenta(StatoMacchina st, bool sensore_alto);

// Si puo' scrivere in flash adesso (nessun controller connesso, nessuna connessione in
// corso, nessun riavvio forzato in corso).
bool flash_libera(int pad_connessi, bool setup_bt, StatoMacchina st);

// Salvataggio differito delle impostazioni cambiate dall'app.
//   sporco:            ci sono modifiche solo in RAM
//   forzato:           l'utente ha chiesto "salva ora" (salta l'attesa di 2 s)
//   ms_da_modifica:    tempo dall'ultima modifica
//   ms_da_fallimento:  tempo dall'ultima scrittura fallita (0xFFFFFFFF = mai)
bool deve_salvare(bool sporco, bool forzato, int pad_connessi, bool setup_bt, StatoMacchina st,
                  uint32_t ms_da_modifica, uint32_t ms_da_fallimento);

// Flag "modalita' aggiornamento al prossimo collegamento": il Pico entra nel bootloader solo se
// un computer lo ha enumerato mentre la BC250 e' spenta (la BC250 spenta non puo' enumerarlo,
// quindi e' per forza un altro computer).
//   ms_host_attivo: da quanto l'USB e' configurato da un host E non sospeso (0 = no). Attenzione:
//                   spenta la BC250 il dispositivo resta "configurato" ma sospeso, quindi conta
//                   solo un host attivo, da almeno T_BOOTSEL_HOST_MS.
bool deve_entrare_in_bootsel(bool armato, uint32_t ms_host_attivo, StatoMacchina st, bool sensore_alto,
                             int pad_connessi);

// Installazione del firmware caricato e verificato. Si installa solo a BC250 spenta e senza
// controller, dopo un'attesa prudente: l'USB della BC250 tiene acceso il Pico ancora un po' dopo
// lo spegnimento e la tensione deve scendere prima che si installi qualcosa.
//   ms_da_spegnimento: da quando GP8 e' andato basso
//   ms_sensore_basso:  da quanto GP26 e' basso senza interruzioni (se risale si riparte da 0)
//   L'attesa (T_INSTALLA_DOPO_SPENTA_MS) vale anche per INSTALLA_ORA dell'app.
bool attesa_installazione(bool pronto, StatoMacchina st, bool sensore_alto, int pad_connessi, bool setup_bt);
bool deve_installare(bool pronto, StatoMacchina st, bool sensore_alto, int pad_connessi, bool setup_bt,
                     uint32_t ms_da_spegnimento, uint32_t ms_sensore_basso);

// Conferma ("buy") di un firmware appena installato, che il bootrom avvia in prova (TBYB): se
// non viene confermato, al riavvio successivo torna quello di prima.
//   sano:                  Bluetooth pronto, USB avviato, abbinamenti leggibili
//   ms_da_avvio:           da quanto gira il ciclo principale
//   accensione_richiesta:  qualcuno vuole accendere la BC250 (tasto o controller), oppure e' gia'
//                          accesa: niente attese, una ricaduta sul firmware vecchio la spegnerebbe
//   flash_libera:          nessun controller connesso (la conferma riscrive un settore di flash)
enum class Conferma : uint8_t { ASPETTA, CONFERMA, RINUNCIA };
Conferma decidi_conferma(bool sano, uint32_t ms_da_avvio, bool accensione_richiesta, bool flash_libera);

#endif // PS250_POLITICHE_H
