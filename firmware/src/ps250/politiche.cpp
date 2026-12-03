//
// PS250 - decisioni su salvataggio, aggiornamento e flash (logica pura).
//

#include "politiche.h"
#include "pb_config.h"

bool macchina_spenta(StatoMacchina st, bool sensore_alto) {
    return (st == StatoMacchina::SPENTA || st == StatoMacchina::PAUSA) && !sensore_alto;
}

bool flash_libera(int pad_connessi, bool setup_bt, StatoMacchina st) {
    return pad_connessi == 0 && !setup_bt && st != StatoMacchina::RIAVVIO;
}

bool deve_salvare(bool sporco, bool forzato, int pad_connessi, bool setup_bt, StatoMacchina st,
                  uint32_t ms_da_modifica, uint32_t ms_da_fallimento) {
    if (!sporco && !forzato) return false;
    if (!flash_libera(pad_connessi, setup_bt, st)) return false;
    if (ms_da_fallimento < T_SALVATAGGIO_RIPROVA_MS) return false;
    return forzato || ms_da_modifica >= T_SALVATAGGIO_ATTESA_MS;
}

bool deve_entrare_in_bootsel(bool armato, uint32_t ms_host_attivo, StatoMacchina st, bool sensore_alto,
                             int pad_connessi) {
    return armato && ms_host_attivo >= T_BOOTSEL_HOST_MS && pad_connessi == 0 && macchina_spenta(st, sensore_alto);
}

bool attesa_installazione(bool pronto, StatoMacchina st, bool sensore_alto, int pad_connessi, bool setup_bt) {
    return pronto && macchina_spenta(st, sensore_alto) && flash_libera(pad_connessi, setup_bt, st);
}

bool deve_installare(bool pronto, StatoMacchina st, bool sensore_alto, int pad_connessi, bool setup_bt,
                     uint32_t ms_da_spegnimento, uint32_t ms_sensore_basso) {
    if (!attesa_installazione(pronto, st, sensore_alto, pad_connessi, setup_bt)) return false;
    return ms_da_spegnimento >= T_INSTALLA_DOPO_SPENTA_MS && ms_sensore_basso >= T_INSTALLA_DOPO_SPENTA_MS;
}

Conferma decidi_conferma(bool sano, uint32_t ms_da_avvio, bool accensione_richiesta, bool flash_libera) {
    if (sano && accensione_richiesta && ms_da_avvio >= T_CONFERMA_MIN_MS) return Conferma::CONFERMA;
    if (sano && flash_libera && ms_da_avvio >= T_CONFERMA_MS) return Conferma::CONFERMA;
    if (ms_da_avvio >= T_CONFERMA_MAX_MS) return Conferma::RINUNCIA;
    return Conferma::ASPETTA;
}
