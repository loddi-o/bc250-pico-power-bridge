//
// Anello LED del tasto: comportamento fisso. Logica pura, aritmetica intera.
//

#include "led_effetti.h"
#include "pb_config.h"

const char *nome_modo_led(ModoLed m) {
    switch (m) {
        case ModoLed::SPENTO:        return "spento";
        case ModoLed::BOOTING:       return "booting (respiro)";
        case ModoLed::LIVE:          return "live (fisso)";
        case ModoLed::ACCOPPIAMENTO: return "accoppiamento (doppio lampo)";
        case ModoLed::SPEGNIMENTO:   return "spegnimento (dissolvenza)";
        case ModoLed::AVVISO:        return "avviso combinazione (lampeggio veloce)";
        case ModoLed::AGGIORNAMENTO: return "aggiornamento firmware (lampeggio lento)";
        case ModoLed::INSTALLAZIONE: return "installazione firmware (3 lampi e pausa)";
    }
    return "?";
}

ModoLed scegli_modo(bool accesa, bool ricerca_forzata, uint32_t ms_da_accensione, uint32_t ms_da_spegnimento,
                    bool avviso, bool aggiornamento, bool installazione) {
    if (installazione) return ModoLed::INSTALLAZIONE;
    if (aggiornamento) return ModoLed::AGGIORNAMENTO;
    if (!accesa) {
        return ms_da_spegnimento < T_EFFETTO_SPEGNIMENTO_MS ? ModoLed::SPEGNIMENTO : ModoLed::SPENTO;
    }
    if (avviso) return ModoLed::AVVISO;
    if (ricerca_forzata) return ModoLed::ACCOPPIAMENTO;
    if (ms_da_accensione < T_BOOTING_MS) return ModoLed::BOOTING;
    return ModoLed::LIVE;
}

uint16_t luminosita_permille(ModoLed m, uint32_t t_ms, uint16_t livello_iniziale) {
    switch (m) {
        case ModoLed::BOOTING: {
            // respiro: onda triangolare di 4 s al quadrato (curva piu' naturale), minimo 5%
            const uint32_t fase = t_ms % 4000u;
            const uint32_t tri = fase < 2000u ? fase : 4000u - fase;  // 0..2000
            const uint32_t q = tri * tri / 4000u;                     // 0..1000
            return static_cast<uint16_t>(50u + q * 950u / 1000u);
        }
        case ModoLed::LIVE:
            return 1000;
        case ModoLed::ACCOPPIAMENTO: {
            // come la barra luminosa del DualSense in associazione: due lampi rapidi, poi pausa
            const uint32_t f = t_ms % 1000u;
            return (f < 100u || (f >= 200u && f < 300u)) ? 1000 : 0;
        }
        case ModoLed::SPEGNIMENTO: {
            if (livello_iniziale > 1000) livello_iniziale = 1000;
            if (t_ms < T_DISSOLVENZA_MS) {
                // dissolvenza lineare dal livello di partenza a 0 in 2 s
                return static_cast<uint16_t>(livello_iniziale * (T_DISSOLVENZA_MS - t_ms) / T_DISSOLVENZA_MS);
            }
            const uint32_t f = t_ms - T_DISSOLVENZA_MS;
            if (f < 400u) return 1000;              // primo lampo lungo
            if (f >= 700u && f < 1100u) return 1000; // secondo lampo lungo
            return 0;
        }
        case ModoLed::AVVISO:
            return (t_ms % 200u) < 100u ? 1000 : 0;  // 5 Hz
        case ModoLed::AGGIORNAMENTO:
            return (t_ms % 1000u) < 500u ? 1000 : 0; // 1 Hz
        case ModoLed::INSTALLAZIONE: {
            const uint32_t f = t_ms % T_CICLO_INSTALLAZIONE_MS;
            return (f < 6u * T_LAMPO_INSTALLAZIONE_MS && (f / T_LAMPO_INSTALLAZIONE_MS) % 2u == 0) ? 1000 : 0;
        }
        case ModoLed::SPENTO:
        default:
            return 0;
    }
}
