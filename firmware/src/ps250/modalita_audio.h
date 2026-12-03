//
// PS250 - modalita' solo audio (logica pura, senza SDK: si prova sul PC).
//
// Con un solo DualSense connesso il pad resta un gamepad per l'host (batteria, jack, audio), ma
// i tasti non arrivano: l'input verso l'host e' neutro. Il pad non vibra, non usa i grilletti
// adattivi ne' il microfono, i LED giocatore sono spenti e la barra luminosa fa un effetto.
// Si esce tenendo premuta una combinazione (preset) per 2..5 s; dopo l'uscita l'input resta
// neutro finche' non si lasciano tutti i tasti. Docs: docs/PROTOCOLLO_USB.md.
//

#ifndef PS250_MODALITA_AUDIO_H
#define PS250_MODALITA_AUDIO_H

#include <cstdint>

#include "protocollo.h"

struct Rgb {
    uint8_t r, g, b;
};

constexpr uint8_t AUDIO_VELOCITA_MIN = 1, AUDIO_VELOCITA_MAX = 10;
constexpr uint8_t AUDIO_LUMINOSITA_MIN = 1, AUDIO_LUMINOSITA_MAX = 100;
constexpr uint8_t AUDIO_SECONDI_MIN = 2, AUDIO_SECONDI_MAX = 5;
constexpr uint32_t T_AUDIO_GIALLO_MS = 125;     // lampeggio giallo a 4 Hz mentre si tiene la combinazione
constexpr Rgb AUDIO_GIALLO = {255, 200, 0};
constexpr uint8_t AUDIO_GRILLETTO_RILASCIATO = 16;   // L2/R2 sotto questa soglia = lasciati

ImpostazioniAudioSolo impostazioni_audio_predefinite();
bool impostazioni_audio_valide(const ImpostazioniAudioSolo &imp);

// Periodo dell'effetto: 6 s a velocita' 1, 1,5 s a velocita' 10.
uint32_t periodo_effetto_ms(uint8_t velocita);

// Colore della barra a t ms dall'inizio della modalita' (le stesse formule dell'anteprima nel plugin).
Rgb colore_effetto(const ImpostazioniAudioSolo &imp, uint32_t t_ms);

// L'effetto cambia nel tempo (serve ricalcolarlo); l'effetto fisso no.
bool effetto_animato(uint8_t effetto);

// --- Report d'ingresso del DualSense (63 byte, senza report ID) ---------------------------------

constexpr unsigned AUDIO_REPORT_LEN = 63;

// Rende neutro un report: stick al centro, grilletti e tasti lasciati, croce direzionale ferma,
// sensori di movimento fermi, touchpad non toccato. Restano contatori, tempi, batteria (52) e
// jack (53): l'host continua a vedere carica e cuffie.
void neutralizza_report(uint8_t *r);

// Tasti premuti, da byte [4] L2, [5] R2, [7], [8], [9] del report grezzo.
enum TastoAudio : uint16_t {
    TA_L1 = 1u << 0, TA_R1 = 1u << 1, TA_L2 = 1u << 2, TA_R2 = 1u << 3, TA_CREATE = 1u << 4,
    TA_OPTIONS = 1u << 5, TA_L3 = 1u << 6, TA_R3 = 1u << 7, TA_QUADRATO = 1u << 8, TA_CROCE = 1u << 9,
    TA_CERCHIO = 1u << 10, TA_TRIANGOLO = 1u << 11, TA_PS = 1u << 12, TA_TOUCHPAD = 1u << 13,
    TA_MUTO = 1u << 14, TA_CROCE_DIREZIONALE = 1u << 15,
};

struct TastiPad {
    uint16_t premuti = 0;   // TastoAudio; L2/R2 contano come premuti appena superano la soglia di riposo
    uint8_t l2 = 0, r2 = 0;
};

TastiPad leggi_tasti(uint8_t l2, uint8_t r2, uint8_t b7, uint8_t b8, uint8_t b9);

// La combinazione di uscita e' tenuta (tutti i suoi tasti; PS, Create, muto e touchpad no).
bool combo_uscita_premuta(uint8_t combo, const TastiPad &t);

// Tasti della combinazione, per il plugin e il registro.
const char *nome_combo_uscita(uint8_t combo);

// --- Stato della modalita' ------------------------------------------------------------------

class ModalitaAudio {
public:
    enum class Fase : uint8_t { SPENTA, ATTIVA, COMBO_TENUTA, ATTESA_RILASCIO };
    enum class Evento : uint8_t { NESSUNO, USCITA, FINITA };

    ModalitaAudio() : imp_(impostazioni_audio_predefinite()) {}

    // Le impostazioni valgono subito, anche a modalita' attiva. False se non valide.
    bool imposta(const ImpostazioniAudioSolo &imp);
    const ImpostazioniAudioSolo &impostazioni() const { return imp_; }

    void entra(uint8_t slot, uint32_t ora_ms);

    // Uscita chiesta dall'app: come la combinazione, l'input torna quando i tasti sono lasciati.
    // Restituisce USCITA se la modalita' era attiva.
    Evento esci(uint32_t ora_ms);

    // Pad disconnesso, secondo pad, macchina spenta: tutto subito.
    void interrompi();

    // Con i tasti grezzi del pad, a ogni giro del ciclo principale.
    //   USCITA: la barra, la vibrazione e il resto tornano all'host (l'input resta neutro).
    //   FINITA: tasti lasciati, l'input torna all'host.
    Evento aggiorna(const TastiPad &t, uint32_t ora_ms);

    Fase fase() const { return fase_; }
    uint8_t slot() const { return slot_; }
    bool stato_sostituito() const { return fase_ == Fase::ATTIVA || fase_ == Fase::COMBO_TENUTA; }
    bool input_neutro() const { return fase_ != Fase::SPENTA; }
    uint8_t avanzamento_pct(uint32_t ora_ms) const;
    StatoAudioSolo stato_protocollo() const;

    // Colore della barra adesso (effetto, o giallo lampeggiante con la combinazione tenuta).
    Rgb colore(uint32_t ora_ms) const;

private:
    ImpostazioniAudioSolo imp_;
    Fase fase_ = Fase::SPENTA;
    uint8_t slot_ = 0xFF;
    uint32_t t_inizio_ = 0;
    uint32_t t_combo_ = 0;
};

#endif // PS250_MODALITA_AUDIO_H
