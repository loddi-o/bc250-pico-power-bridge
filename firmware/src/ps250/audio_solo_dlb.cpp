//
// PS250 - modalita' solo audio: aggancio a DS5-Linux-Bridge.
//

#include "audio_solo.h"

#include <cstring>

#include "pico/time.h"

#include "audio.h"
#include "bt.h"
#include "log_ps250.h"
#include "modalita_audio.h"
#include "state_mgr.h"
#include "pb_dongle.h"
#include "tier.h"

// main.cpp di DS5-Linux-Bridge
void on_bt_data(uint8_t slot, CHANNEL_TYPE channel, uint8_t *data, uint16_t len);
void state_push_slot_to_bt(uint8_t slot);
extern bool spk_active;


namespace {

constexpr uint16_t BT_OFFSET_REPORT = 3;         // 0xA1, 0x31, flag, poi il report da 63 byte
constexpr uint32_t T_LUCE_MS = 50;               // ricalcolo dell'effetto (20 Hz)
constexpr uint32_t T_LUCE_FISSA_MS = 1000;       // effetto fisso: un invio al secondo basta
constexpr uint32_t T_ATTIVITA_MS = 1000;

ModalitaAudio modalita;

// Scritti dal callback Bluetooth, letti dal ciclo principale: stesso core (BTstack in polling).
volatile uint8_t slot_neutro = 0xFF;             // slot con l'input neutro, 0xFF = nessuno
volatile uint8_t grezzi[5] = {0, 0, 0x08, 0, 0}; // [4] L2, [5] R2, [7], [8], [9] del report vero
uint8_t copia[96];

Rgb colore = {0, 0, 0};                         // colore attuale dell'effetto
uint8_t riga_host[63];
uint8_t riga_al_pad[63];                        // quella che state_get() manda al pad
uint8_t slot_sostituito = 0xFF;
bool inviato = false;
uint32_t t_luce = 0, t_invio = 0, t_attivita = 0;

uint32_t ora_ms() {
    return to_ms_since_boot(get_absolute_time());
}

// Callback Bluetooth a modalita' attiva: il report del pad diventa neutro, poi tutto come sempre
// (on_bt_data gestisce jack, muto, risveglio e coda verso l'host con il report neutro).
void __not_in_flash_func(audio_solo_on_bt_data)(uint8_t slot, CHANNEL_TYPE channel, uint8_t *data, uint16_t len) {
    if (slot == slot_neutro && channel == INTERRUPT && len >= BT_OFFSET_REPORT + AUDIO_REPORT_LEN &&
        data[1] == 0x31 && !(data[2] >> 1 & 1)) {
        const uint8_t *r = data + BT_OFFSET_REPORT;
        grezzi[0] = r[4];
        grezzi[1] = r[5];
        grezzi[2] = r[7];
        grezzi[3] = r[8];
        grezzi[4] = r[9];
        // Il report e' lungo 78 byte; oltre la copia c'e' solo la coda, che on_bt_data non usa.
        const uint16_t n = len < sizeof(copia) ? len : static_cast<uint16_t>(sizeof(copia));
        memcpy(copia, data, n);
        neutralizza_report(copia + BT_OFFSET_REPORT);
        on_bt_data(slot, channel, copia, n);
        return;
    }
    on_bt_data(slot, channel, data, len);
}

// I frame audio verso il pad portano gia' lo stato (circa 94 al secondo): basta aspettarli.
bool audio_scorre(uint8_t slot) {
    return spk_active && tier_audio_allowed() && tier_audio_slot() == slot;
}

void manda_stato(uint8_t slot) {
    if (!audio_scorre(slot)) state_push_slot_to_bt(slot);
}

// La riga che state_get() manda al pad: stato dell'host con i campi della modalita' sostituiti.
// Restituisce true se e' cambiata (l'host ha cambiato qualcosa, o il colore).
bool prepara_riga(uint8_t slot) {
    state_get_host(slot, riga_host);
    uint8_t *d = riga_host;
    d[0] |= 0x0C;                   // grilletti adattivi: si applica lo "spento" qui sotto
    d[1] |= 0x57;                   // luce del muto, muto, colore, LED giocatore, potenza dei motori
    d[2] = d[3] = 0;                // niente vibrazione
    d[8] = 0;                       // luce del muto spenta
    d[9] |= 0x90;                   // microfono e aptica muti
    memset(d + 10, 0, 22);          // grilletti adattivi spenti (destro 10..20, sinistro 21..31)
    d[36] = 0x77;                   // motori dei grilletti e della vibrazione al minimo
    d[43] = 0;                      // LED giocatore spenti
    d[44] = colore.r;
    d[45] = colore.g;
    d[46] = colore.b;
    if (memcmp(riga_al_pad, riga_host, sizeof riga_host) == 0) return false;
    memcpy(riga_al_pad, riga_host, sizeof riga_host);
    return true;
}

// Riga aggiornata a ogni giro; al pad si manda quando cambia, e comunque una volta al secondo.
void aggiorna_riga(uint32_t ora) {
    const uint8_t slot = modalita.slot();
    const bool cambiata = prepara_riga(slot);
    if (!inviato || cambiata || ora - t_invio >= T_LUCE_FISSA_MS) {
        manda_stato(slot);
        inviato = true;
        t_invio = ora;
    }
}

// La barra, la vibrazione e il resto tornano all'host.
void ridai_stato(uint8_t slot) {
    if (slot_sostituito < BT_MAX_SLOTS) state_sostituisci_riga(slot_sostituito, nullptr);
    slot_sostituito = 0xFF;
    audio_blocca_mic(false);
    if (slot < BT_MAX_SLOTS && pb_pad_connesso(slot)) manda_stato(slot);
}

// L'input torna all'host: di nuovo il callback originale.
void ridai_input() {
    slot_neutro = 0xFF;
    bt_register_data_callback(on_bt_data);
}

} // namespace


uint8_t audio_solo_entra() {
    if (bt_connected_count() != 1) return ERR_UN_SOLO_PAD;
    const int slot = bt_lowest_connected_slot();
    if (slot < 0) return ERR_UN_SOLO_PAD;
    const uint32_t ora = ora_ms();
    modalita.entra(static_cast<uint8_t>(slot), ora);
    colore = modalita.colore(ora);
    slot_neutro = static_cast<uint8_t>(slot);
    bt_register_data_callback(audio_solo_on_bt_data);
    audio_blocca_mic(true);
    prepara_riga(static_cast<uint8_t>(slot));
    slot_sostituito = static_cast<uint8_t>(slot);
    state_sostituisci_riga(slot_sostituito, riga_al_pad);
    bt_slot_segna_attivita(static_cast<uint8_t>(slot));
    inviato = false;
    t_luce = t_attivita = ora;
    aggiorna_riga(ora);
    const ImpostazioniAudioSolo &imp = modalita.impostazioni();
    ps250_log("modalita' solo audio: attiva sullo slot %d (effetto %u, uscita %s per %u s)", slot, imp.effetto,
              nome_combo_uscita(imp.combo), imp.secondi);
    return ERR_NESSUNO;
}

uint8_t audio_solo_esci() {
    const uint8_t slot = modalita.slot();
    if (modalita.esci(ora_ms()) == ModalitaAudio::Evento::USCITA) {
        ps250_log("modalita' solo audio: uscita chiesta dall'app, input all'host appena i tasti sono lasciati");
        ridai_stato(slot);
    }
    return ERR_NESSUNO;
}

uint8_t audio_solo_imposta(const ImpostazioniAudioSolo &imp) {
    if (!modalita.imposta(imp)) return ERR_VALORE;
    if (modalita.stato_sostituito()) {
        const uint32_t ora = ora_ms();
        colore = modalita.colore(ora);
        aggiorna_riga(ora);
    }
    return ERR_NESSUNO;
}

void audio_solo_leggi(AudioSoloPs250 &out) {
    const uint32_t ora = ora_ms();
    out.stato = modalita.stato_protocollo();
    out.slot = modalita.slot();
    out.uscita_pct = modalita.avanzamento_pct(ora);
    out.attesa_rilascio = modalita.fase() == ModalitaAudio::Fase::ATTESA_RILASCIO;
    out.imp = modalita.impostazioni();
}

bool audio_solo_input_neutro(uint8_t slot) {
    return slot_neutro == slot;
}

void audio_solo_tasti_grezzi(uint8_t &l2, uint8_t &r2, uint8_t &b8, uint8_t &b9) {
    l2 = grezzi[0];
    r2 = grezzi[1];
    b8 = grezzi[3];
    b9 = grezzi[4];
}

void audio_solo_interrompi(const char *motivo) {
    if (modalita.fase() == ModalitaAudio::Fase::SPENTA) return;
    const uint8_t slot = modalita.slot();
    const bool sostituito = modalita.stato_sostituito();
    modalita.interrompi();
    if (sostituito) ridai_stato(slot);
    ridai_input();
    ps250_log("modalita' solo audio: chiusa (%s)", motivo);
}

void audio_solo_controller_connesso(uint8_t slot) {
    (void) slot;
    audio_solo_interrompi("un altro controller si e' connesso");
}

void audio_solo_controller_disconnesso(uint8_t slot) {
    if (slot == modalita.slot()) audio_solo_interrompi("controller disconnesso");
}

void audio_solo_task() {
    if (modalita.fase() == ModalitaAudio::Fase::SPENTA) return;
    const uint32_t ora = ora_ms();
    const uint8_t slot = modalita.slot();
    if (!pb_pad_connesso(slot)) {
        audio_solo_interrompi("controller non piu' connesso");
        return;
    }
    if (ora - t_attivita >= T_ATTIVITA_MS) {
        bt_slot_segna_attivita(slot);
        t_attivita = ora;
    }
    const TastiPad t = leggi_tasti(grezzi[0], grezzi[1], grezzi[2], grezzi[3], grezzi[4]);
    const ModalitaAudio::Fase prima = modalita.fase();
    switch (modalita.aggiorna(t, ora)) {
        case ModalitaAudio::Evento::USCITA:
            ps250_log("modalita' solo audio: combinazione di uscita tenuta, input all'host appena i tasti sono lasciati");
            ridai_stato(slot);
            break;
        case ModalitaAudio::Evento::FINITA:
            ridai_input();
            ps250_log("modalita' solo audio: finita, controller di nuovo normale");
            return;
        default:
            break;
    }
    if (!modalita.stato_sostituito()) return;
    // Combinazione appena premuta o lasciata: il giallo (o l'effetto) parte subito.
    const bool cambio = modalita.fase() != prima;
    const bool animato = effetto_animato(modalita.impostazioni().effetto) ||
                         modalita.fase() == ModalitaAudio::Fase::COMBO_TENUTA;
    if (cambio || (animato && ora - t_luce >= T_LUCE_MS)) {
        t_luce = ora;
        colore = modalita.colore(ora);
    }
    // Ogni giro: cosi' anche i cambi dell'host (volume, per esempio) arrivano subito.
    aggiorna_riga(ora);
}
