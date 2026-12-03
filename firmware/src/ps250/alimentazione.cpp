//
// Macchina a stati dell'alimentazione ATX della BC250.
//
//   SPENTA --(tasto / controller)--> ACCENSIONE --(GP26 alto)--> ACCESA
//   ACCENSIONE --(10 s senza GP26)--> SPENTA
//   ACCESA --(GP26 basso)--> IN_SPEGNIMENTO --(3 s basso)--> PAUSA --(15 s)--> SPENTA
//   IN_SPEGNIMENTO --(GP26 torna alto)--> ACCESA
//   ACCESA / IN_SPEGNIMENTO --(tasto 4 s)--> PAUSA (spegnimento forzato)
//   PAUSA --(controller)--> ACCENSIONE (dopo T_SPENTA_MIN_MS da quando GP8 e' basso)
//

#include "alimentazione.h"
#include "pb_config.h"

#include <cstdio>

const char *nome_stato(StatoMacchina s) {
    switch (s) {
        case StatoMacchina::SPENTA:         return "SPENTA";
        case StatoMacchina::ACCENSIONE:     return "ACCENSIONE";
        case StatoMacchina::ACCESA:         return "ACCESA";
        case StatoMacchina::IN_SPEGNIMENTO: return "IN_SPEGNIMENTO";
        case StatoMacchina::PAUSA:          return "PAUSA";
        case StatoMacchina::RIAVVIO:        return "RIAVVIO";
    }
    return "?";
}

const char *nome_origine(Origine o) {
    switch (o) {
        case Origine::TASTO:             return "tasto";
        case Origine::CONTROLLER:        return "controller";
        case Origine::NUOVO_ABBINAMENTO: return "nuovo abbinamento";
    }
    return "?";
}

void Alimentazione::vai_a(StatoMacchina nuovo, uint32_t ora_ms) {
    const StatoMacchina vecchio = stato_;
    stato_ = nuovo;
    t_stato_ = ora_ms;
    if (vecchio != nuovo) {
        az_.stato_cambiato(vecchio, nuovo);
    }
}

void Alimentazione::avvia(bool sensore_alto, uint32_t ora_ms) {
    in_attesa_ = false;
    if (sensore_alto) {
        az_.ps_on(true);
        mai_acceso_ = false;
        az_.log("avvio sicuro: BC250 gia' accesa, GP8 alto");
        stato_ = StatoMacchina::ACCESA;
        t_accensione_ = ora_ms - 0x7FFFFFFFu; // accesa "da sempre": anello subito fisso
    } else {
        az_.ps_on(false);
        mai_acceso_ = true;
        stato_ = StatoMacchina::SPENTA;
    }
    t_stato_ = ora_ms;
    t_rilascio_ = ora_ms;
    t_spegnimento_ = ora_ms - 0x7FFFFFFFu; // nessun effetto di spegnimento all'avvio del Pico
    az_.stato_cambiato(stato_, stato_);
}

void Alimentazione::accendi_ora(uint32_t ora_ms) {
    in_attesa_ = false;
    az_.ps_on(true);
    mai_acceso_ = false;
    t_accensione_ = ora_ms;
    vai_a(StatoMacchina::ACCENSIONE, ora_ms);
}

void Alimentazione::richiedi_accensione(Origine o, uint32_t ora_ms) {
    char buf[96];
    if (bloccata_) {
        snprintf(buf, sizeof buf, "accensione richiesta (%s): attendo la conferma del firmware nuovo",
                 nome_origine(o));
        az_.log(buf);
        in_attesa_ = true;
        origine_attesa_ = o;
        return;
    }
    if (!mai_acceso_ && ora_ms - t_rilascio_ < T_SPENTA_MIN_MS) {
        const uint32_t mancano = T_SPENTA_MIN_MS - (ora_ms - t_rilascio_);
        snprintf(buf, sizeof buf, "accensione richiesta (%s): attendo ancora %lu ms di spento",
                 nome_origine(o), static_cast<unsigned long>(mancano));
        az_.log(buf);
        in_attesa_ = true;
        origine_attesa_ = o;
        return;
    }
    snprintf(buf, sizeof buf, "ACCENSIONE richiesta (%s)", nome_origine(o));
    az_.log(buf);
    accendi_ora(ora_ms);
}

void Alimentazione::spegni(StatoMacchina destinazione, const char *motivo, uint32_t ora_ms) {
    char buf[96];
    snprintf(buf, sizeof buf, "spegnimento: %s -> GP8 basso", motivo);
    az_.log(buf);
    az_.ps_on(false);
    t_rilascio_ = ora_ms;
    t_spegnimento_ = ora_ms;
    in_attesa_ = false;
    vai_a(destinazione, ora_ms);
    // Qualunque sia il motivo, a macchina spenta i controller vanno disconnessi:
    // cosi' la prossima pressione di PS crea una nuova connessione (risveglio).
    az_.disconnetti_tutti();
}

void Alimentazione::aggiorna(bool sensore_alto, uint32_t ora_ms) {
    switch (stato_) {
        case StatoMacchina::SPENTA:
        case StatoMacchina::PAUSA:
            if (in_attesa_ && !bloccata_ && (mai_acceso_ || ora_ms - t_rilascio_ >= T_SPENTA_MIN_MS)) {
                char buf[64];
                snprintf(buf, sizeof buf, "ACCENSIONE (%s), tempo minimo di spento trascorso",
                         nome_origine(origine_attesa_));
                az_.log(buf);
                accendi_ora(ora_ms);
                break;
            }
            if (stato_ == StatoMacchina::PAUSA && ora_ms - t_stato_ >= T_PAUSA_MS) {
                az_.log("fine pausa");
                vai_a(StatoMacchina::SPENTA, ora_ms);
            }
            break;

        case StatoMacchina::ACCENSIONE:
            if (sensore_alto) {
                char buf[64];
                snprintf(buf, sizeof buf, "BC250 accesa dopo %lu ms",
                         static_cast<unsigned long>(ora_ms - t_stato_));
                az_.log(buf);
                vai_a(StatoMacchina::ACCESA, ora_ms);
            } else if (ora_ms - t_stato_ >= T_TIMEOUT_ACCENSIONE_MS) {
                spegni(StatoMacchina::SPENTA, "timeout di accensione (GP26 non e' salito)", ora_ms);
            }
            break;

        case StatoMacchina::ACCESA:
            if (!sensore_alto) {
                az_.log("GP26 basso: la BC250 si sta spegnendo?");
                vai_a(StatoMacchina::IN_SPEGNIMENTO, ora_ms);
            }
            break;

        case StatoMacchina::RIAVVIO:
            if (ora_ms - t_stato_ >= T_RIAVVIO_SPENTO_MS) {
                az_.log("riavvio forzato: riaccendo");
                accendi_ora(ora_ms);
            }
            break;

        case StatoMacchina::IN_SPEGNIMENTO:
            if (sensore_alto) {
                az_.log("GP26 di nuovo alto: BC250 accesa");
                vai_a(StatoMacchina::ACCESA, ora_ms);
            } else if (ora_ms - t_stato_ >= T_SPEGNIMENTO_MS) {
                spegni(StatoMacchina::PAUSA, "BC250 spenta da 3 s (spegnimento da Bazzite)", ora_ms);
            }
            break;
    }
}

void Alimentazione::evento_tasto(EventoTasto e, uint32_t ora_ms) {
    switch (stato_) {
        case StatoMacchina::SPENTA:
            // qualsiasi pressione accende subito
            if (e == EventoTasto::PRESSIONE) {
                richiedi_accensione(Origine::TASTO, ora_ms);
            }
            break;

        case StatoMacchina::ACCESA:
        case StatoMacchina::IN_SPEGNIMENTO:
            switch (e) {
                case EventoTasto::LUNGA_4S:
                    spegni(StatoMacchina::PAUSA, "spegnimento forzato (tasto tenuto 4 s)", ora_ms);
                    break;
                case EventoTasto::DOPPIO_CLICK:
                    az_.log("doppio click: avvio abbinamento");
                    az_.avvia_abbinamento();
                    break;
                case EventoTasto::CLICK_SINGOLO:
                    az_.click_singolo();
                    break;
                case EventoTasto::PRESSIONE_MEDIA:
                    az_.log("pressione fra 1 e 4 s: nessuna azione");
                    break;
                default:
                    break;
            }
            break;

        case StatoMacchina::ACCENSIONE:
        case StatoMacchina::PAUSA:
        case StatoMacchina::RIAVVIO:
            if (e != EventoTasto::NESSUNO) {
                char buf[64];
                snprintf(buf, sizeof buf, "tasto ignorato (%s) in %s", nome_evento_tasto(e), nome_stato(stato_));
                az_.log(buf);
            }
            break;
    }
}

void Alimentazione::controller_connesso(bool nuovo, uint32_t ora_ms) {
    const Origine o = nuovo ? Origine::NUOVO_ABBINAMENTO : Origine::CONTROLLER;
    switch (stato_) {
        case StatoMacchina::SPENTA:
        case StatoMacchina::PAUSA:
            // anche in pausa il controller riaccende (scelta dell'utente),
            // rispettando il tempo minimo di spento
            richiedi_accensione(o, ora_ms);
            break;
        default:
            // a macchina accesa, in accensione o in riavvio le connessioni non cambiano nulla
            break;
    }
}

bool Alimentazione::spegnimento_forzato(uint32_t ora_ms) {
    if (stato_ != StatoMacchina::ACCESA && stato_ != StatoMacchina::IN_SPEGNIMENTO) {
        az_.log("spegnimento dal controller ignorato: la macchina non e' accesa");
        return false;
    }
    spegni(StatoMacchina::PAUSA, "spegnimento forzato dal controller (Create+Options+L1+R1)", ora_ms);
    return true;
}

bool Alimentazione::riavvio_forzato(uint32_t ora_ms) {
    if (stato_ != StatoMacchina::ACCESA && stato_ != StatoMacchina::IN_SPEGNIMENTO) {
        az_.log("riavvio dal controller ignorato: la macchina non e' accesa");
        return false;
    }
    az_.log("riavvio forzato dal controller (Create+Options+L2+R2) -> GP8 basso per 5 s");
    az_.ps_on(false);
    t_rilascio_ = ora_ms;
    t_spegnimento_ = ora_ms;  // l'anello fa la dissolvenza come in uno spegnimento
    in_attesa_ = false;
    vai_a(StatoMacchina::RIAVVIO, ora_ms);
    // il DualSense resta connesso: dopo il riavvio si continua a usare senza ripremere PS
    return true;
}
