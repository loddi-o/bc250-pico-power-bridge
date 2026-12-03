//
// Combinazioni di tasti sul DualSense, lette dal report gia' ricevuto (logica pura).
//
//   Create + Options + L1 + R1          tenuti 5 s   -> spegnimento forzato
//   Create + Options + L2 + R2 (a fondo) tenuti 5 s  -> riavvio forzato
//   PS + Options                        tenuti 1,5 s -> spegni solo quel DualSense
//
// PS + Options non usa Triangolo: PS + Triangolo/Cerchio/Croce/Quadrato servono al DualSense
// per passare da un dispositivo abbinato all'altro (multi-dispositivo Sony).
//
// Dopo 2 s di spegnimento/riavvio tenuti premuti avviso_attivo() diventa vero (l'anello
// lampeggia): mollando prima dei 5 s non succede nulla. Ogni combinazione scatta una sola
// volta e si riarma solo quando viene rilasciata.
//
// Layout del report DualSense (USB 0x01 senza report id = interrupt_in_data):
//   [4] L2 analogico, [5] R2 analogico
//   [8] bit 0 L1, bit 1 R1, bit 4 Create, bit 5 Options
//   [9] bit 0 PS
//

#ifndef PB_COMBO_PAD_H
#define PB_COMBO_PAD_H

#include <cstdint>

enum class EventoCombo : uint8_t {
    NESSUNO,
    SPEGNIMENTO,       // Create + Options + L1 + R1 per 5 s
    RIAVVIO,           // Create + Options + L2 + R2 per 5 s
    SPEGNI_CONTROLLER, // PS + Options per 1,5 s
};

const char *nome_evento_combo(EventoCombo e);

class ComboPad {
public:
    // Da chiamare periodicamente (ogni ~20 ms) con i byte del report.
    EventoCombo aggiorna(uint8_t l2, uint8_t r2, uint8_t b8, uint8_t b9, uint32_t ora_ms);

    // Nessun controller connesso: dimentica tutto.
    void azzera();

    // Spegnimento o riavvio tenuti da almeno 2 s (per l'anello LED).
    bool avviso_attivo() const { return avviso_; }

private:
    enum class Quale : uint8_t { NESSUNA, SPEGNIMENTO, RIAVVIO, PAD_OFF };

    Quale attiva_ = Quale::NESSUNA;
    uint32_t t_inizio_ = 0;
    bool scattata_ = false;   // gia' eseguita: aspetto il rilascio
    bool avviso_ = false;
};

#endif // PB_COMBO_PAD_H
