//
// Tasto di accensione: antirimbalzo e riconoscimento dei gesti.
// Logica pura: niente hardware, il tempo arriva come parametro. Si puo' provare
// anche sul PC (vedi power_bridge_test/test_logica.cpp).
//

#ifndef PB_TASTO_H
#define PB_TASTO_H

#include <cstdint>

enum class EventoTasto : uint8_t {
    NESSUNO,
    PRESSIONE,       // fronte di pressione (dopo l'antirimbalzo), sempre emesso
    CLICK_SINGOLO,   // pressione < 1 s e nessuna seconda pressione entro 400 ms
    DOPPIO_CLICK,    // due pressioni < 1 s, al massimo 400 ms fra rilascio e seconda pressione
    PRESSIONE_MEDIA, // rilasciato fra 1 e 4 s: nessuna azione, solo log
    LUNGA_4S,        // tenuto 4 s: scatta mentre e' ancora premuto
};

const char *nome_evento_tasto(EventoTasto e);

class Tasto {
public:
    // Da chiamare spesso (a ogni giro del ciclo principale).
    // premuto: lettura grezza del pin gia' convertita (true = premuto).
    // Restituisce al massimo un evento per chiamata.
    EventoTasto aggiorna(bool premuto, uint32_t ora_ms);

    // Annulla il gesto in corso. Se il tasto e' premuto, il rilascio che segue
    // viene ignorato e non genera eventi.
    void ignora_fino_al_rilascio();

    bool premuto() const { return stabile_; }

private:
    enum class Fase : uint8_t { RIPOSO, PREMUTO, ATTESA_SECONDO, IGNORA };

    // antirimbalzo
    bool stabile_ = false;
    bool grezzo_prec_ = false;
    uint32_t t_cambio_grezzo_ = 0;

    // gesti
    Fase fase_ = Fase::RIPOSO;
    bool secondo_ = false;       // la pressione in corso e' la seconda di un possibile doppio click
    uint32_t t_pressione_ = 0;
    uint32_t t_rilascio_ = 0;
};

#endif // PB_TASTO_H
