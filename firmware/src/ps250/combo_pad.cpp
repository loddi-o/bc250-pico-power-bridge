//
// Combinazioni di tasti sul DualSense (logica pura).
//

#include "combo_pad.h"
#include "pb_config.h"

const char *nome_evento_combo(EventoCombo e) {
    switch (e) {
        case EventoCombo::NESSUNO:           return "nessuno";
        case EventoCombo::SPEGNIMENTO:       return "spegnimento forzato (Create+Options+L1+R1)";
        case EventoCombo::RIAVVIO:           return "riavvio forzato (Create+Options+L2+R2)";
        case EventoCombo::SPEGNI_CONTROLLER: return "spegni il DualSense (PS+Options)";
    }
    return "?";
}

void ComboPad::azzera() {
    attiva_ = Quale::NESSUNA;
    scattata_ = false;
    avviso_ = false;
}

EventoCombo ComboPad::aggiorna(uint8_t l2, uint8_t r2, uint8_t b8, uint8_t b9, uint32_t ora_ms) {
    const bool l1 = b8 & 0x01, r1 = b8 & 0x02, create = b8 & 0x10, options = b8 & 0x20;
    const bool ps = b9 & 0x01;
    const bool grilletti = l2 >= SOGLIA_GRILLETTO && r2 >= SOGLIA_GRILLETTO;
    const bool un_grilletto = l2 >= SOGLIA_GRILLETTO || r2 >= SOGLIA_GRILLETTO;

    // Quale combinazione e' premuta adesso (combinazioni ambigue = nessuna). PS separa le
    // combinazioni della macchina (senza PS) da quella del controller (con PS).
    Quale ora_premuta = Quale::NESSUNA;
    if (!ps && create && options && l1 && r1 && !grilletti) ora_premuta = Quale::SPEGNIMENTO;
    else if (!ps && create && options && grilletti && !l1 && !r1) ora_premuta = Quale::RIAVVIO;
    else if (ps && options && !create && !l1 && !r1 && !un_grilletto) ora_premuta = Quale::PAD_OFF;

    if (ora_premuta != attiva_) {
        // cambiata (o rilasciata): riparte da capo e si riarma
        attiva_ = ora_premuta;
        t_inizio_ = ora_ms;
        scattata_ = false;
        avviso_ = false;
        return EventoCombo::NESSUNO;
    }
    if (attiva_ == Quale::NESSUNA || scattata_) {
        avviso_ = false;
        return EventoCombo::NESSUNO;
    }

    const uint32_t tenuta = ora_ms - t_inizio_;
    if (attiva_ == Quale::PAD_OFF) {
        if (tenuta >= T_COMBO_PAD_OFF_MS) {
            scattata_ = true;
            return EventoCombo::SPEGNI_CONTROLLER;
        }
        return EventoCombo::NESSUNO;
    }
    avviso_ = tenuta >= T_COMBO_AVVISO_MS;
    if (tenuta >= T_COMBO_MS) {
        scattata_ = true;
        avviso_ = false;
        return attiva_ == Quale::SPEGNIMENTO ? EventoCombo::SPEGNIMENTO : EventoCombo::RIAVVIO;
    }
    return EventoCombo::NESSUNO;
}
