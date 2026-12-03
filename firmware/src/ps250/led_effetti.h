//
// Anello LED del tasto: comportamento fisso. Logica pura (testabile sul PC), solo
// aritmetica intera: niente float, niente math.h.
//
//   macchina spenta                        -> spento
//   primi 20 s dopo un'accensione          -> respiro      ("booting")
//   dopo                                   -> fisso        ("live")
//   finestra di abbinamento aperta         -> doppio lampo rapido, come il DualSense in associazione
//   spegnimento dell'alimentatore          -> dissolvenza 2 s + doppio lampo lungo, poi spento
//   combinazione di spegnimento/riavvio tenuta da 2 s -> lampeggio veloce di avviso
//   firmware nuovo in caricamento o in installazione  -> lampeggio lento (1 Hz)
//

#ifndef PB_LED_EFFETTI_H
#define PB_LED_EFFETTI_H

#include <cstdint>

enum class ModoLed : uint8_t {
    SPENTO,
    BOOTING,        // respiro
    LIVE,           // fisso
    ACCOPPIAMENTO,  // doppio lampo rapido ripetuto
    SPEGNIMENTO,    // dissolvenza + doppio lampo lungo
    AVVISO,         // lampeggio veloce: combinazione di spegnimento/riavvio in corso sul DualSense
    AGGIORNAMENTO,  // lampeggio lento: firmware nuovo in caricamento o in installazione
};

const char *nome_modo_led(ModoLed m);

// Durata totale dell'effetto di spegnimento: 2 s di dissolvenza + lampo 400 / pausa 300 / lampo 400.
constexpr uint32_t T_DISSOLVENZA_MS = 2000;
constexpr uint32_t T_EFFETTO_SPEGNIMENTO_MS = T_DISSOLVENZA_MS + 400 + 300 + 400;

// Quale modo deve mostrare l'anello.
//   accesa:            macchina in ACCENSIONE, ACCESA o IN_SPEGNIMENTO
//   ricerca_forzata:   finestra di abbinamento aperta (doppio click, BOOTSEL o app)
//   ms_da_accensione:  millisecondi da quando GP8 e' andato alto
//   ms_da_spegnimento: millisecondi da quando GP8 e' andato basso spegnendo la macchina
//   avviso:            combinazione di spegnimento/riavvio tenuta da almeno 2 s
//   aggiornamento:     firmware nuovo in caricamento o in installazione (vince su tutto)
ModoLed scegli_modo(bool accesa, bool ricerca_forzata, uint32_t ms_da_accensione, uint32_t ms_da_spegnimento,
                    bool avviso = false, bool aggiornamento = false);

// Luminosita' in millesimi (0 = spento, 1000 = massimo).
//   t_ms: millisecondi dall'inizio del modo
//   livello_iniziale: per SPEGNIMENTO, la luminosita' da cui parte la dissolvenza
uint16_t luminosita_permille(ModoLed m, uint32_t t_ms, uint16_t livello_iniziale);

#endif // PB_LED_EFFETTI_H
