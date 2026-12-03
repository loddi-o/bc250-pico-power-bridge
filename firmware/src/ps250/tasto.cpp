//
// Tasto di accensione: antirimbalzo e riconoscimento dei gesti.
//

#include "tasto.h"
#include "pb_config.h"

const char *nome_evento_tasto(EventoTasto e) {
    switch (e) {
        case EventoTasto::NESSUNO:         return "NESSUNO";
        case EventoTasto::PRESSIONE:       return "PRESSIONE";
        case EventoTasto::CLICK_SINGOLO:   return "CLICK_SINGOLO";
        case EventoTasto::DOPPIO_CLICK:    return "DOPPIO_CLICK";
        case EventoTasto::PRESSIONE_MEDIA: return "PRESSIONE_MEDIA";
        case EventoTasto::LUNGA_4S:        return "LUNGA_4S";
    }
    return "?";
}

void Tasto::ignora_fino_al_rilascio() {
    secondo_ = false;
    fase_ = stabile_ ? Fase::IGNORA : Fase::RIPOSO;
}

EventoTasto Tasto::aggiorna(bool premuto, uint32_t ora_ms) {
    // --- Antirimbalzo: lo stato stabile cambia solo se la lettura grezza resta
    // uguale per almeno T_ANTIRIMBALZO_MS.
    if (premuto != grezzo_prec_) {
        grezzo_prec_ = premuto;
        t_cambio_grezzo_ = ora_ms;
    }
    bool fronte = false;
    if (premuto != stabile_ && ora_ms - t_cambio_grezzo_ >= T_ANTIRIMBALZO_MS) {
        stabile_ = premuto;
        fronte = true;
    }

    // --- Gesti
    switch (fase_) {
        case Fase::RIPOSO:
            if (fronte && stabile_) {
                fase_ = Fase::PREMUTO;
                secondo_ = false;
                t_pressione_ = ora_ms;
                return EventoTasto::PRESSIONE;
            }
            break;

        case Fase::PREMUTO:
            if (!stabile_) {
                // rilasciato
                const uint32_t durata = ora_ms - t_pressione_;
                if (durata < T_CLICK_MAX_MS) {
                    if (secondo_) {
                        secondo_ = false;
                        fase_ = Fase::RIPOSO;
                        return EventoTasto::DOPPIO_CLICK;
                    }
                    fase_ = Fase::ATTESA_SECONDO;
                    t_rilascio_ = ora_ms;
                    return EventoTasto::NESSUNO;
                }
                secondo_ = false;
                fase_ = Fase::RIPOSO;
                return EventoTasto::PRESSIONE_MEDIA;
            }
            if (ora_ms - t_pressione_ >= T_LUNGA_MS) {
                // scatta mentre il tasto e' ancora premuto; il rilascio va ignorato
                secondo_ = false;
                fase_ = Fase::IGNORA;
                return EventoTasto::LUNGA_4S;
            }
            break;

        case Fase::ATTESA_SECONDO:
            if (fronte && stabile_) {
                if (ora_ms - t_rilascio_ <= T_DOPPIO_MS) {
                    fase_ = Fase::PREMUTO;
                    secondo_ = true;
                    t_pressione_ = ora_ms;
                    return EventoTasto::PRESSIONE;
                }
            }
            if (ora_ms - t_rilascio_ > T_DOPPIO_MS) {
                // finestra chiusa: era un click singolo. Se nello stesso istante
                // e' arrivata una nuova pressione, la gestiamo al giro dopo.
                fase_ = Fase::RIPOSO;
                if (fronte && stabile_) {
                    // pressione arrivata appena fuori finestra: inizia un nuovo gesto
                    fase_ = Fase::PREMUTO;
                    secondo_ = false;
                    t_pressione_ = ora_ms;
                }
                return EventoTasto::CLICK_SINGOLO;
            }
            break;

        case Fase::IGNORA:
            if (!stabile_) {
                fase_ = Fase::RIPOSO;
            }
            break;
    }
    return EventoTasto::NESSUNO;
}
