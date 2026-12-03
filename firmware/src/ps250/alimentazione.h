//
// Macchina a stati dell'alimentazione ATX della BC250.
// Logica pura: legge eventi (tasto, controller, sensore) e comanda l'hardware
// solo attraverso l'interfaccia AzioniAlimentazione.
//

#ifndef PB_ALIMENTAZIONE_H
#define PB_ALIMENTAZIONE_H

#include <cstdint>
#include "tasto.h"

enum class StatoMacchina : uint8_t {
    SPENTA,          // alimentatore in standby, GP8 basso
    ACCENSIONE,      // GP8 alto, aspetto che GP26 salga (timeout 10 s)
    ACCESA,          // BC250 accesa
    IN_SPEGNIMENTO,  // GP26 basso, conto 3 s prima di rilasciare GP8
    PAUSA,           // 15 s dopo lo spegnimento: tasto ignorato
    RIAVVIO,         // riavvio forzato: GP8 basso per 5 s, poi si riaccende (controller NON disconnesso)
};

const char *nome_stato(StatoMacchina s);

// Chi ha chiesto l'accensione (solo per il log).
enum class Origine : uint8_t { TASTO, CONTROLLER, NUOVO_ABBINAMENTO };

const char *nome_origine(Origine o);

// Quello che la macchina a stati chiede all'hardware e al dongle.
class AzioniAlimentazione {
public:
    virtual ~AzioniAlimentazione() = default;
    virtual void ps_on(bool acceso) = 0;             // GP8
    virtual void disconnetti_tutti() = 0;            // disconnette i controller, abbinamenti intatti
    virtual void avvia_abbinamento() = 0;            // come 1 pressione di BOOTSEL
    virtual void click_singolo() = 0;                // aggancio per usi futuri
    virtual void stato_cambiato(StatoMacchina da, StatoMacchina a) = 0;
    virtual void log(const char *messaggio) = 0;
};

class Alimentazione {
public:
    explicit Alimentazione(AzioniAlimentazione &azioni) : az_(azioni) {}

    // Avvio sicuro: se la BC250 e' gia' accesa, GP8 va subito alto e si parte da ACCESA.
    void avvia(bool sensore_alto, uint32_t ora_ms);

    // Da chiamare ogni T_LETTURA_SENSORE_MS con la lettura di GP26: gestisce
    // anche timeout, ritardo di spegnimento, pausa e accensioni in attesa.
    void aggiorna(bool sensore_alto, uint32_t ora_ms);

    void evento_tasto(EventoTasto e, uint32_t ora_ms);

    // Un DualSense ha aperto il canale HID. nuovo = abbinamento appena riuscito.
    void controller_connesso(bool nuovo, uint32_t ora_ms);

    // Combinazioni sul DualSense (solo a macchina accesa). Restituiscono true se eseguite.
    bool spegnimento_forzato(uint32_t ora_ms);  // come il tasto tenuto 4 s
    bool riavvio_forzato(uint32_t ora_ms);      // spento 5 s, poi riacceso; controller connesso

    // Firmware in prova: le accensioni restano in attesa finche' non viene sbloccata.
    void blocca_accensione(bool bloccata) { bloccata_ = bloccata; }
    bool accensione_bloccata() const { return bloccata_; }

    StatoMacchina stato() const { return stato_; }
    bool accensione_in_attesa() const { return in_attesa_; }

    // Per l'anello LED.
    bool macchina_accesa() const {
        return stato_ == StatoMacchina::ACCENSIONE || stato_ == StatoMacchina::ACCESA ||
               stato_ == StatoMacchina::IN_SPEGNIMENTO;
    }
    uint32_t ms_da_accensione(uint32_t ora_ms) const { return ora_ms - t_accensione_; }
    uint32_t ms_da_spegnimento(uint32_t ora_ms) const { return ora_ms - t_spegnimento_; }

private:
    void vai_a(StatoMacchina nuovo, uint32_t ora_ms);
    void richiedi_accensione(Origine o, uint32_t ora_ms);
    void accendi_ora(uint32_t ora_ms);
    void spegni(StatoMacchina destinazione, const char *motivo, uint32_t ora_ms);

    AzioniAlimentazione &az_;
    StatoMacchina stato_ = StatoMacchina::SPENTA;
    uint32_t t_stato_ = 0;        // ingresso nello stato attuale
    uint32_t t_rilascio_ = 0;     // ultima volta che GP8 e' andato basso
    uint32_t t_accensione_ = 0;   // ultima volta che GP8 e' andato alto
    uint32_t t_spegnimento_ = 0;  // ultima volta che la macchina e' stata spenta (GP8 basso)
    bool mai_acceso_ = true;      // dall'avvio GP8 non e' mai stato alto: nessun tempo minimo
    bool in_attesa_ = false;      // accensione richiesta, aspetta T_SPENTA_MIN_MS (o lo sblocco)
    bool bloccata_ = false;       // firmware in prova: niente accensioni
    Origine origine_attesa_ = Origine::TASTO;
};

#endif // PB_ALIMENTAZIONE_H
