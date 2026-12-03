//
// PS250 - modalita' solo audio (logica pura).
//

#include "modalita_audio.h"

#include <cmath>

#include "pb_config.h"

ImpostazioniAudioSolo impostazioni_audio_predefinite() {
    ImpostazioniAudioSolo imp{};
    imp.effetto = EFF_RESPIRO;
    imp.rgb[0] = 0;
    imp.rgb[1] = 72;
    imp.rgb[2] = 255;
    imp.velocita = 5;
    imp.luminosita = 40;
    imp.combo = USCITA_L1_R1_CROCE;
    imp.secondi = 3;
    return imp;
}

bool impostazioni_audio_valide(const ImpostazioniAudioSolo &imp) {
    return imp.effetto < PS250_N_EFFETTI && imp.combo < PS250_N_COMBO_USCITA &&
           imp.velocita >= AUDIO_VELOCITA_MIN && imp.velocita <= AUDIO_VELOCITA_MAX &&
           imp.luminosita >= AUDIO_LUMINOSITA_MIN && imp.luminosita <= AUDIO_LUMINOSITA_MAX &&
           imp.secondi >= AUDIO_SECONDI_MIN && imp.secondi <= AUDIO_SECONDI_MAX;
}

uint32_t periodo_effetto_ms(uint8_t velocita) {
    if (velocita < AUDIO_VELOCITA_MIN) velocita = AUDIO_VELOCITA_MIN;
    if (velocita > AUDIO_VELOCITA_MAX) velocita = AUDIO_VELOCITA_MAX;
    return 6000u - (velocita - 1u) * 500u;
}

bool effetto_animato(uint8_t effetto) {
    return effetto != EFF_FISSO;
}

namespace {

constexpr float DUE_PI = 6.28318530718f;

struct Colore {
    float r, g, b;
};

// Tinta (0..360) a saturazione e valore pieni.
Colore tinta(float gradi) {
    float h = std::fmod(std::fmod(gradi, 360.0f) + 360.0f, 360.0f) / 60.0f;
    const float x = 1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f);
    switch (static_cast<int>(h) % 6) {
        case 0:  return {1, x, 0};
        case 1:  return {x, 1, 0};
        case 2:  return {0, 1, x};
        case 3:  return {0, x, 1};
        case 4:  return {x, 0, 1};
        default: return {1, 0, x};
    }
}

uint8_t arrotonda(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(v + 0.5f);
}

} // namespace

Rgb colore_effetto(const ImpostazioniAudioSolo &imp, uint32_t t) {
    const uint32_t p = periodo_effetto_ms(imp.velocita);
    const float x = static_cast<float>(t % p) / static_cast<float>(p);
    const uint32_t giro = t / p;
    const float respiro = 0.05f + 0.95f * (1.0f - std::cos(DUE_PI * x)) / 2.0f;
    const float pulsazione = x < 0.15f ? x / 0.15f : std::exp(-4.0f * (x - 0.15f) / 0.85f);
    Colore base = {imp.rgb[0] / 255.0f, imp.rgb[1] / 255.0f, imp.rgb[2] / 255.0f};
    float livello = 1.0f;
    switch (imp.effetto) {
        case EFF_RESPIRO:
            livello = respiro;
            break;
        case EFF_PULSAZIONE:
            livello = pulsazione;
            break;
        case EFF_ARCOBALENO:
            base = tinta(360.0f * static_cast<float>(t % (2 * p)) / static_cast<float>(2 * p));
            break;
        case EFF_ARCOBALENO_RESPIRO:
            base = tinta(60.0f * static_cast<float>(giro % 6));
            livello = respiro;
            break;
        case EFF_PULSAZIONE_RGB: {
            const uint32_t c = giro % 3;
            base = {c == 0 ? 1.0f : 0.0f, c == 1 ? 1.0f : 0.0f, c == 2 ? 1.0f : 0.0f};
            livello = pulsazione;
            break;
        }
        default:
            break;
    }
    uint8_t lum = imp.luminosita;
    if (lum > AUDIO_LUMINOSITA_MAX) lum = AUDIO_LUMINOSITA_MAX;
    const float k = livello * static_cast<float>(lum) / 100.0f * 255.0f;
    return {arrotonda(base.r * k), arrotonda(base.g * k), arrotonda(base.b * k)};
}

// --- Report d'ingresso ----------------------------------------------------------------------

namespace {

// Giroscopio e accelerometro di un DualSense fermo sul tavolo (byte 15..26 del report di riposo
// di DS5-Linux-Bridge, idle_input_report in main.cpp).
constexpr uint8_t SENSORI_FERMI[12] = {0x01, 0x00, 0x0e, 0x00, 0xef, 0xff, 0x03, 0x03, 0x7b, 0x1b, 0x18, 0xf0};

} // namespace

void neutralizza_report(uint8_t *r) {
    r[0] = r[1] = r[2] = r[3] = 0x80;          // stick
    r[4] = r[5] = 0;                            // L2, R2 analogici
    r[7] = 0x08;                                // croce direzionale ferma, tasti frontali lasciati
    r[8] = r[9] = r[10] = 0;                    // spalle, Create/Options/L3/R3, PS/touchpad/muto
    for (unsigned i = 0; i < sizeof(SENSORI_FERMI); i++) r[15 + i] = SENSORI_FERMI[i];
    for (unsigned dito = 0; dito < 2; dito++) { // touchpad: bit 7 = nessun dito, coordinate a 0
        uint8_t *p = r + 32 + 4 * dito;
        p[0] = static_cast<uint8_t>(p[0] | 0x80);
        p[1] = p[2] = p[3] = 0;
    }
}

TastiPad leggi_tasti(uint8_t l2, uint8_t r2, uint8_t b7, uint8_t b8, uint8_t b9) {
    TastiPad t;
    t.l2 = l2;
    t.r2 = r2;
    uint16_t m = 0;
    if (b8 & 0x01) m |= TA_L1;
    if (b8 & 0x02) m |= TA_R1;
    if ((b8 & 0x04) || l2 >= AUDIO_GRILLETTO_RILASCIATO) m |= TA_L2;
    if ((b8 & 0x08) || r2 >= AUDIO_GRILLETTO_RILASCIATO) m |= TA_R2;
    if (b8 & 0x10) m |= TA_CREATE;
    if (b8 & 0x20) m |= TA_OPTIONS;
    if (b8 & 0x40) m |= TA_L3;
    if (b8 & 0x80) m |= TA_R3;
    if (b7 & 0x10) m |= TA_QUADRATO;
    if (b7 & 0x20) m |= TA_CROCE;
    if (b7 & 0x40) m |= TA_CERCHIO;
    if (b7 & 0x80) m |= TA_TRIANGOLO;
    if ((b7 & 0x0F) != 0x08) m |= TA_CROCE_DIREZIONALE;
    if (b9 & 0x01) m |= TA_PS;
    if (b9 & 0x02) m |= TA_TOUCHPAD;
    if (b9 & 0x04) m |= TA_MUTO;
    t.premuti = m;
    return t;
}

bool combo_uscita_premuta(uint8_t combo, const TastiPad &t) {
    constexpr uint16_t VIETATI = TA_PS | TA_CREATE | TA_MUTO | TA_TOUCHPAD;
    if (t.premuti & VIETATI) return false;
    const uint16_t m = t.premuti;
    switch (combo) {
        case USCITA_L1_R1_CROCE:     return (m & (TA_L1 | TA_R1 | TA_CROCE)) == (TA_L1 | TA_R1 | TA_CROCE);
        case USCITA_L1_R1_TRIANGOLO: return (m & (TA_L1 | TA_R1 | TA_TRIANGOLO)) == (TA_L1 | TA_R1 | TA_TRIANGOLO);
        case USCITA_L2_R2_CROCE:
            return (m & TA_CROCE) && t.l2 >= SOGLIA_GRILLETTO && t.r2 >= SOGLIA_GRILLETTO;
        case USCITA_L3_R3_OPTIONS:   return (m & (TA_L3 | TA_R3 | TA_OPTIONS)) == (TA_L3 | TA_R3 | TA_OPTIONS);
        default:                     return false;
    }
}

const char *nome_combo_uscita(uint8_t combo) {
    switch (combo) {
        case USCITA_L1_R1_CROCE:     return "L1+R1+Croce";
        case USCITA_L1_R1_TRIANGOLO: return "L1+R1+Triangolo";
        case USCITA_L2_R2_CROCE:     return "L2+R2 (a fondo)+Croce";
        case USCITA_L3_R3_OPTIONS:   return "L3+R3+Options";
        default:                     return "?";
    }
}

// --- Stato ------------------------------------------------------------------------------------

bool ModalitaAudio::imposta(const ImpostazioniAudioSolo &imp) {
    if (!impostazioni_audio_valide(imp)) return false;
    imp_ = imp;
    return true;
}

void ModalitaAudio::entra(uint8_t slot, uint32_t ora_ms) {
    if (fase_ == Fase::SPENTA || slot != slot_) t_inizio_ = ora_ms;
    slot_ = slot;
    fase_ = Fase::ATTIVA;
}

ModalitaAudio::Evento ModalitaAudio::esci(uint32_t) {
    if (!stato_sostituito()) return Evento::NESSUNO;
    fase_ = Fase::ATTESA_RILASCIO;
    return Evento::USCITA;
}

void ModalitaAudio::interrompi() {
    fase_ = Fase::SPENTA;
    slot_ = 0xFF;
}

ModalitaAudio::Evento ModalitaAudio::aggiorna(const TastiPad &t, uint32_t ora_ms) {
    switch (fase_) {
        case Fase::SPENTA:
            return Evento::NESSUNO;
        case Fase::ATTIVA:
            if (combo_uscita_premuta(imp_.combo, t)) {
                fase_ = Fase::COMBO_TENUTA;
                t_combo_ = ora_ms;
            }
            return Evento::NESSUNO;
        case Fase::COMBO_TENUTA:
            if (!combo_uscita_premuta(imp_.combo, t)) {
                fase_ = Fase::ATTIVA;
                return Evento::NESSUNO;
            }
            if (ora_ms - t_combo_ >= imp_.secondi * 1000u) {
                fase_ = Fase::ATTESA_RILASCIO;
                return Evento::USCITA;
            }
            return Evento::NESSUNO;
        case Fase::ATTESA_RILASCIO:
            if (t.premuti == 0) {
                fase_ = Fase::SPENTA;
                slot_ = 0xFF;
                return Evento::FINITA;
            }
            return Evento::NESSUNO;
    }
    return Evento::NESSUNO;
}

uint8_t ModalitaAudio::avanzamento_pct(uint32_t ora_ms) const {
    if (fase_ == Fase::ATTESA_RILASCIO) return 100;
    if (fase_ != Fase::COMBO_TENUTA) return 0;
    const uint32_t tenuta = ora_ms - t_combo_, totale = imp_.secondi * 1000u;
    return static_cast<uint8_t>(tenuta >= totale ? 100 : tenuta * 100u / totale);
}

StatoAudioSolo ModalitaAudio::stato_protocollo() const {
    switch (fase_) {
        case Fase::ATTIVA:       return AUDIO_ATTIVA;
        case Fase::COMBO_TENUTA: return AUDIO_USCITA;
        default:                 return AUDIO_SPENTA;
    }
}

Rgb ModalitaAudio::colore(uint32_t ora_ms) const {
    if (fase_ == Fase::COMBO_TENUTA) {
        const bool acceso = ((ora_ms - t_combo_) / T_AUDIO_GIALLO_MS) % 2 == 0;
        return acceso ? AUDIO_GIALLO : Rgb{0, 0, 0};
    }
    return colore_effetto(imp_, ora_ms - t_inizio_);
}
