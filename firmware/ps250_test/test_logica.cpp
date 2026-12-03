//
// Test della logica pura di PS250 (tasto, alimentazione, anello LED, combinazioni,
// click del BOOTSEL, decisioni su flash e aggiornamento, caricamento del firmware)
// con tempo simulato. Si compila sul PC con -DPB_TEST_HOST (strumenti/prova_logica.ps1).
//

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "alimentazione.h"
#include "caricamento.h"
#include "coda_uart.h"
#include "combo_pad.h"
#include "conta_click.h"
#include "led_effetti.h"
#include "pb_config.h"
#include "politiche.h"
#include "protocollo.h"
#include "tasto.h"

namespace {

int fallimenti = 0;
int controlli = 0;

void verifica(bool ok, const char *descrizione, int riga) {
    controlli++;
    if (!ok) {
        fallimenti++;
        printf("  FALLITO (riga %d): %s\n", riga, descrizione);
    }
}

#define VERIFICA(cond) verifica((cond), #cond, __LINE__)

// --- Tasto -----------------------------------------------------------------

struct SimTasto {
    Tasto t;
    uint32_t ora = 1000;
    std::vector<EventoTasto> eventi;

    // Tiene il tasto nello stato indicato per 'durata' ms, a passi di 1 ms.
    void tieni(bool premuto, uint32_t durata) {
        for (uint32_t i = 0; i < durata; i++) {
            const EventoTasto e = t.aggiorna(premuto, ora);
            if (e != EventoTasto::NESSUNO) eventi.push_back(e);
            ora++;
        }
    }

    // Solo gli eventi di gesto (senza PRESSIONE).
    std::vector<EventoTasto> gesti() const {
        std::vector<EventoTasto> v;
        for (auto e : eventi) if (e != EventoTasto::PRESSIONE) v.push_back(e);
        return v;
    }
};

void test_tasto() {
    printf("[test] tasto\n");
    {   // click singolo: evento solo dopo la finestra di 400 ms
        SimTasto s;
        s.tieni(false, 100);
        s.tieni(true, 200);
        s.tieni(false, 300);
        VERIFICA(s.gesti().empty());
        s.tieni(false, 200);
        VERIFICA(s.gesti().size() == 1 && s.gesti()[0] == EventoTasto::CLICK_SINGOLO);
        VERIFICA(s.eventi.size() == 2 && s.eventi[0] == EventoTasto::PRESSIONE);
    }
    {   // doppio click
        SimTasto s;
        s.tieni(true, 150);
        s.tieni(false, 250);
        s.tieni(true, 150);
        s.tieni(false, 1000);
        VERIFICA(s.gesti().size() == 1 && s.gesti()[0] == EventoTasto::DOPPIO_CLICK);
    }
    {   // seconda pressione oltre i 400 ms: due click singoli
        SimTasto s;
        s.tieni(true, 150);
        s.tieni(false, 600);
        s.tieni(true, 150);
        s.tieni(false, 600);
        auto g = s.gesti();
        VERIFICA(g.size() == 2 && g[0] == EventoTasto::CLICK_SINGOLO && g[1] == EventoTasto::CLICK_SINGOLO);
    }
    {   // pressione di 1,5 s: nessuna azione
        SimTasto s;
        s.tieni(true, 1500);
        s.tieni(false, 1000);
        auto g = s.gesti();
        VERIFICA(g.size() == 1 && g[0] == EventoTasto::PRESSIONE_MEDIA);
    }
    {   // tenuto 4 s: LUNGA_4S mentre e' premuto, rilascio ignorato
        SimTasto s;
        s.tieni(true, T_LUNGA_MS + T_ANTIRIMBALZO_MS - 5);
        VERIFICA(s.gesti().empty());
        s.tieni(true, 10);
        VERIFICA(s.gesti().size() == 1 && s.gesti()[0] == EventoTasto::LUNGA_4S);
        s.tieni(true, 2000);
        s.tieni(false, 1000);
        VERIFICA(s.gesti().size() == 1);
    }
    {   // rimbalzi piu' corti di 30 ms: nessun evento
        SimTasto s;
        for (int i = 0; i < 10; i++) {
            s.tieni(true, 5);
            s.tieni(false, 5);
        }
        s.tieni(false, 1000);
        VERIFICA(s.eventi.empty());
    }
    {   // pressione con rimbalzi: un solo click
        SimTasto s;
        s.tieni(true, 3); s.tieni(false, 2); s.tieni(true, 4); s.tieni(false, 3);
        s.tieni(true, 200);
        s.tieni(false, 3); s.tieni(true, 2);
        s.tieni(false, 1000);
        auto g = s.gesti();
        VERIFICA(g.size() == 1 && g[0] == EventoTasto::CLICK_SINGOLO);
    }
    {   // seconda pressione lunga: niente doppio click
        SimTasto s;
        s.tieni(true, 150);
        s.tieni(false, 200);
        s.tieni(true, 1500);
        s.tieni(false, 1000);
        auto g = s.gesti();
        VERIFICA(g.size() == 1 && g[0] == EventoTasto::PRESSIONE_MEDIA);
    }
    {   // seconda pressione tenuta 4 s: lo spegnimento forzato funziona comunque
        SimTasto s;
        s.tieni(true, 150);
        s.tieni(false, 200);
        s.tieni(true, 4200);
        s.tieni(false, 1000);
        auto g = s.gesti();
        VERIFICA(g.size() == 1 && g[0] == EventoTasto::LUNGA_4S);
    }
    {   // ignora_fino_al_rilascio
        SimTasto s;
        s.tieni(true, 100);
        s.t.ignora_fino_al_rilascio();
        s.tieni(true, 5000);
        s.tieni(false, 1000);
        VERIFICA(s.gesti().empty());
        s.tieni(true, 100);
        s.tieni(false, 1000);
        VERIFICA(s.gesti().size() == 1 && s.gesti()[0] == EventoTasto::CLICK_SINGOLO);
    }
}

// --- Alimentazione -----------------------------------------------------------

class AzioniFinte final : public AzioniAlimentazione {
public:
    bool gp8 = false;
    int disconnessioni = 0;
    int abbinamenti = 0;
    int click = 0;
    int cambi_stato = 0;
    bool verbose = false;

    void ps_on(bool acceso) override { gp8 = acceso; }
    void disconnetti_tutti() override { disconnessioni++; }
    void avvia_abbinamento() override { abbinamenti++; }
    void click_singolo() override { click++; }
    void stato_cambiato(StatoMacchina, StatoMacchina) override { cambi_stato++; }
    void log(const char *m) override { if (verbose) printf("    log: %s\n", m); }
};

struct SimAlim {
    AzioniFinte az;
    Alimentazione a{az};
    uint32_t ora = 5000;
    bool sensore = false;

    // Fa passare il tempo chiamando aggiorna() ogni 100 ms.
    void passa(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += T_LETTURA_SENSORE_MS) {
            ora += T_LETTURA_SENSORE_MS;
            a.aggiorna(sensore, ora);
        }
    }
};

void test_alimentazione() {
    printf("[test] alimentazione\n");
    {   // avvio a macchina spenta
        SimAlim s;
        s.a.avvia(false, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::SPENTA && !s.az.gp8);
    }
    {   // avvio sicuro a macchina accesa
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCESA && s.az.gp8);
        s.passa(5000);
        VERIFICA(s.a.stato() == StatoMacchina::ACCESA && s.az.gp8);
    }
    {   // tasto: accensione riuscita
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8);
        s.passa(1000);
        s.sensore = true;
        s.passa(200);
        VERIFICA(s.a.stato() == StatoMacchina::ACCESA && s.az.gp8);
    }
    {   // timeout di accensione: GP8 basso, SPENTA, controller disconnessi
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        s.passa(T_TIMEOUT_ACCENSIONE_MS - 200);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE);
        s.passa(300);
        VERIFICA(s.a.stato() == StatoMacchina::SPENTA && !s.az.gp8 && s.az.disconnessioni == 1);
    }
    {   // spegnimento da Bazzite: 3 s di sensore basso, poi pausa di 15 s
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        s.sensore = false;
        s.passa(2500);
        VERIFICA(s.a.stato() == StatoMacchina::IN_SPEGNIMENTO && s.az.gp8);
        s.passa(700);
        VERIFICA(s.a.stato() == StatoMacchina::PAUSA && !s.az.gp8 && s.az.disconnessioni == 1);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::PAUSA && !s.az.gp8);
        s.passa(T_PAUSA_MS);
        VERIFICA(s.a.stato() == StatoMacchina::SPENTA);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8);
    }
    {   // sensore che scende per poco: resta accesa
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        s.sensore = false;
        s.passa(1000);
        s.sensore = true;
        s.passa(500);
        VERIFICA(s.a.stato() == StatoMacchina::ACCESA && s.az.gp8 && s.az.disconnessioni == 0);
    }
    {   // spegnimento forzato: GP8 basso subito, pausa
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        s.a.evento_tasto(EventoTasto::LUNGA_4S, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::PAUSA && !s.az.gp8 && s.az.disconnessioni == 1);
    }
    {   // doppio click e click singolo a macchina accesa
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        s.a.evento_tasto(EventoTasto::DOPPIO_CLICK, s.ora);
        s.a.evento_tasto(EventoTasto::CLICK_SINGOLO, s.ora);
        s.a.evento_tasto(EventoTasto::PRESSIONE_MEDIA, s.ora);
        VERIFICA(s.az.abbinamenti == 1 && s.az.click == 1 && s.a.stato() == StatoMacchina::ACCESA && s.az.gp8);
    }
    {   // tasto ignorato durante l'accensione
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        s.a.evento_tasto(EventoTasto::LUNGA_4S, s.ora);
        s.a.evento_tasto(EventoTasto::DOPPIO_CLICK, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8 && s.az.abbinamenti == 0);
    }
    {   // controller a macchina spenta: accende subito (dopo l'avvio nessun tempo minimo)
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.controller_connesso(false, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8);
    }
    {   // nuovo abbinamento a macchina spenta: accende
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.controller_connesso(true, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8);
    }
    {   // controller a macchina accesa: nessun effetto
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        s.a.controller_connesso(false, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCESA && s.az.gp8 && s.az.cambi_stato == 1);
    }
    {   // controller durante la pausa: riaccende, ma solo dopo T_SPENTA_MIN_MS
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        s.a.evento_tasto(EventoTasto::LUNGA_4S, s.ora);
        s.sensore = false;
        s.passa(1000);
        s.a.controller_connesso(false, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::PAUSA && !s.az.gp8 && s.a.accensione_in_attesa());
        s.passa(T_SPENTA_MIN_MS - 1000 - 200);
        VERIFICA(!s.az.gp8);
        s.passa(300);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8);
    }
    {   // controller durante la pausa, oltre il tempo minimo: riaccende subito
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        s.a.evento_tasto(EventoTasto::LUNGA_4S, s.ora);
        s.sensore = false;
        s.passa(8000);
        VERIFICA(s.a.stato() == StatoMacchina::PAUSA);
        s.a.controller_connesso(false, s.ora);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8);
    }
    {   // tasto subito dopo un timeout di accensione: aspetta il tempo minimo
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        s.passa(T_TIMEOUT_ACCENSIONE_MS + 100);
        VERIFICA(s.a.stato() == StatoMacchina::SPENTA && !s.az.gp8);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        VERIFICA(!s.az.gp8 && s.a.accensione_in_attesa());
        s.passa(T_SPENTA_MIN_MS);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8);
    }
}

// --- Anello LED -------------------------------------------------------------

void test_led() {
    printf("[test] anello LED\n");
    // priorita': spenta > accoppiamento > booting (20 s) > live
    VERIFICA(scegli_modo(false, true, 0, 0xFFFFFFFFu) == ModoLed::SPENTO);
    VERIFICA(scegli_modo(false, false, 0, 0) == ModoLed::SPEGNIMENTO);
    VERIFICA(scegli_modo(false, false, 0, T_EFFETTO_SPEGNIMENTO_MS - 1) == ModoLed::SPEGNIMENTO);
    VERIFICA(scegli_modo(false, false, 0, T_EFFETTO_SPEGNIMENTO_MS) == ModoLed::SPENTO);
    VERIFICA(scegli_modo(true, true, 0, 0) == ModoLed::ACCOPPIAMENTO);
    VERIFICA(scegli_modo(true, false, 0, 0) == ModoLed::BOOTING);
    VERIFICA(scegli_modo(true, false, T_BOOTING_MS - 1, 0) == ModoLed::BOOTING);
    VERIFICA(scegli_modo(true, false, T_BOOTING_MS, 0) == ModoLed::LIVE);
    VERIFICA(scegli_modo(true, true, T_BOOTING_MS * 5, 0) == ModoLed::ACCOPPIAMENTO);
    // respiro: sempre fra 5% e 100%, raggiunge entrambi gli estremi
    bool ok = true;
    uint16_t minimo = 1000, massimo = 0;
    for (uint32_t t = 0; t < 12000; t += 3) {
        const uint16_t l = luminosita_permille(ModoLed::BOOTING, t, 0);
        if (l < 50 || l > 1000) ok = false;
        if (l < minimo) minimo = l;
        if (l > massimo) massimo = l;
    }
    VERIFICA(ok && minimo == 50 && massimo >= 990);
    VERIFICA(luminosita_permille(ModoLed::LIVE, 123456, 0) == 1000);
    VERIFICA(luminosita_permille(ModoLed::SPENTO, 5, 900) == 0);
    // accoppiamento: on 0-100, off 100-200, on 200-300, off 300-1000, ripetuto
    VERIFICA(luminosita_permille(ModoLed::ACCOPPIAMENTO, 50, 0) == 1000);
    VERIFICA(luminosita_permille(ModoLed::ACCOPPIAMENTO, 150, 0) == 0);
    VERIFICA(luminosita_permille(ModoLed::ACCOPPIAMENTO, 250, 0) == 1000);
    VERIFICA(luminosita_permille(ModoLed::ACCOPPIAMENTO, 600, 0) == 0);
    VERIFICA(luminosita_permille(ModoLed::ACCOPPIAMENTO, 1050, 0) == 1000);
    // spegnimento: dissolvenza monotona da 1000 a 0 in 2 s, poi due lampi lunghi, poi spento
    bool decrescente = true;
    uint16_t prec = 1001;
    for (uint32_t t = 0; t < T_DISSOLVENZA_MS; t += 10) {
        const uint16_t l = luminosita_permille(ModoLed::SPEGNIMENTO, t, 1000);
        if (l > prec) decrescente = false;
        prec = l;
    }
    VERIFICA(decrescente && luminosita_permille(ModoLed::SPEGNIMENTO, 0, 1000) == 1000);
    VERIFICA(luminosita_permille(ModoLed::SPEGNIMENTO, 1990, 1000) <= 10);
    VERIFICA(luminosita_permille(ModoLed::SPEGNIMENTO, 1000, 400) == 200);   // parte dal livello attuale
    VERIFICA(luminosita_permille(ModoLed::SPEGNIMENTO, T_DISSOLVENZA_MS + 200, 1000) == 1000);  // 1° lampo
    VERIFICA(luminosita_permille(ModoLed::SPEGNIMENTO, T_DISSOLVENZA_MS + 500, 1000) == 0);     // pausa
    VERIFICA(luminosita_permille(ModoLed::SPEGNIMENTO, T_DISSOLVENZA_MS + 900, 1000) == 1000);  // 2° lampo
    VERIFICA(luminosita_permille(ModoLed::SPEGNIMENTO, T_EFFETTO_SPEGNIMENTO_MS, 1000) == 0);   // fine
}

void test_tempi_alimentazione() {
    printf("[test] tempi di accensione e spegnimento\n");
    {   // avvio a macchina spenta: nessun effetto di spegnimento
        SimAlim s;
        s.a.avvia(false, s.ora);
        VERIFICA(!s.a.macchina_accesa());
        VERIFICA(scegli_modo(false, false, 0, s.a.ms_da_spegnimento(s.ora)) == ModoLed::SPENTO);
    }
    {   // avvio sicuro: subito live
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        VERIFICA(s.a.macchina_accesa());
        VERIFICA(scegli_modo(true, false, s.a.ms_da_accensione(s.ora), 0) == ModoLed::LIVE);
    }
    {   // accensione dal tasto: booting per 20 s, poi live; spegnimento: effetto di spegnimento
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        VERIFICA(s.a.macchina_accesa() && s.a.ms_da_accensione(s.ora) == 0);
        s.sensore = true;
        s.passa(10000);
        VERIFICA(scegli_modo(true, false, s.a.ms_da_accensione(s.ora), 0) == ModoLed::BOOTING);
        s.passa(10100);
        VERIFICA(scegli_modo(true, false, s.a.ms_da_accensione(s.ora), 0) == ModoLed::LIVE);
        s.sensore = false;
        s.passa(3200);  // 3 s di sensore basso -> PAUSA
        VERIFICA(!s.a.macchina_accesa() && s.a.ms_da_spegnimento(s.ora) < 200);
        VERIFICA(scegli_modo(false, false, 0, s.a.ms_da_spegnimento(s.ora)) == ModoLed::SPEGNIMENTO);
        s.passa(T_EFFETTO_SPEGNIMENTO_MS);
        VERIFICA(scegli_modo(false, false, 0, s.a.ms_da_spegnimento(s.ora)) == ModoLed::SPENTO);
    }
    {   // accensione dal controller e spegnimento forzato
        SimAlim s;
        s.a.avvia(false, s.ora);
        s.a.controller_connesso(false, s.ora);
        VERIFICA(s.a.macchina_accesa() && s.a.ms_da_accensione(s.ora) == 0);
        s.sensore = true;
        s.passa(500);
        s.a.evento_tasto(EventoTasto::LUNGA_4S, s.ora);
        VERIFICA(!s.a.macchina_accesa() && s.a.ms_da_spegnimento(s.ora) == 0);
    }
}

// --- Combinazioni sul DualSense ----------------------------------------------

// byte del report: L2, R2, [8], [9]
struct Tasti { uint8_t l2 = 0, r2 = 0, b8 = 0, b9 = 0; };

const Tasti SPEGNI{0, 0, 0x10 | 0x20 | 0x01 | 0x02, 0};    // Create+Options+L1+R1
const Tasti RIAVVIA{255, 250, 0x10 | 0x20 | 0x04 | 0x08, 0}; // Create+Options+L2+R2 a fondo
const Tasti PS_OPT{0, 0, 0x20, 0x01};                         // PS+Options
const Tasti RIPOSO{};

struct SimCombo {
    ComboPad c;
    uint32_t ora = 1000;
    std::vector<EventoCombo> eventi;
    bool avviso_visto = false;
    // tiene i tasti per 'ms', leggendo ogni 20 ms come il firmware
    void tieni(const Tasti &t, uint32_t ms) {
        for (uint32_t x = 0; x < ms; x += T_LETTURA_PAD_MS) {
            const EventoCombo e = c.aggiorna(t.l2, t.r2, t.b8, t.b9, ora);
            if (e != EventoCombo::NESSUNO) eventi.push_back(e);
            if (c.avviso_attivo()) avviso_visto = true;
            ora += T_LETTURA_PAD_MS;
        }
    }
};

void test_combo() {
    printf("[test] combinazioni sul DualSense\n");
    {   // spegnimento: avviso a 2 s, scatta a 5 s, una volta sola
        SimCombo s;
        s.tieni(SPEGNI, T_COMBO_AVVISO_MS - 100);
        VERIFICA(!s.c.avviso_attivo() && s.eventi.empty());
        s.tieni(SPEGNI, 200);
        VERIFICA(s.c.avviso_attivo() && s.eventi.empty());
        s.tieni(SPEGNI, T_COMBO_MS - T_COMBO_AVVISO_MS + 100);
        VERIFICA(s.eventi.size() == 1 && s.eventi[0] == EventoCombo::SPEGNIMENTO && !s.c.avviso_attivo());
        s.tieni(SPEGNI, 10000);                     // continuando a tenere non riscatta
        VERIFICA(s.eventi.size() == 1);
        s.tieni(RIPOSO, 200);
        s.tieni(SPEGNI, T_COMBO_MS + 100);          // dopo il rilascio si riarma
        VERIFICA(s.eventi.size() == 2);
    }
    {   // mollare prima dei 5 s: niente
        SimCombo s;
        s.tieni(SPEGNI, 3000);
        VERIFICA(s.avviso_visto);
        s.tieni(RIPOSO, 2000);
        VERIFICA(s.eventi.empty() && !s.c.avviso_attivo());
    }
    {   // riavvio
        SimCombo s;
        s.tieni(RIAVVIA, T_COMBO_MS + 100);
        VERIFICA(s.eventi.size() == 1 && s.eventi[0] == EventoCombo::RIAVVIO && s.avviso_visto);
    }
    {   // grilletti non a fondo: niente riavvio
        SimCombo s;
        Tasti t = RIAVVIA; t.l2 = 200;
        s.tieni(t, T_COMBO_MS + 500);
        VERIFICA(s.eventi.empty());
    }
    {   // tutti e sei i tasti insieme: ambiguo, niente
        SimCombo s;
        Tasti t = RIAVVIA; t.b8 |= 0x01 | 0x02;
        s.tieni(t, T_COMBO_MS + 500);
        VERIFICA(s.eventi.empty());
    }
    {   // tre tasti su quattro: niente
        SimCombo s;
        Tasti t = SPEGNI; t.b8 &= static_cast<uint8_t>(~0x20);   // senza Options
        s.tieni(t, T_COMBO_MS + 500);
        VERIFICA(s.eventi.empty());
    }
    {   // PS + Options: 1,5 s, senza avviso sull'anello
        SimCombo s;
        s.tieni(PS_OPT, T_COMBO_PAD_OFF_MS - 100);
        VERIFICA(s.eventi.empty());
        s.tieni(PS_OPT, 200);
        VERIFICA(s.eventi.size() == 1 && s.eventi[0] == EventoCombo::SPEGNI_CONTROLLER && !s.avviso_visto);
    }
    {   // PS + Triangolo non fa piu' niente (e' il cambio di dispositivo del DualSense)
        SimCombo s;
        Tasti t; t.b9 = 0x01;
        s.tieni(t, 5000);
        VERIFICA(s.eventi.empty());
    }
    {   // PS + Options con Create, L1 o un grilletto a fondo: ambiguo, niente
        SimCombo s1, s2, s3;
        Tasti a = PS_OPT; a.b8 |= 0x10;
        Tasti b = PS_OPT; b.b8 |= 0x01;
        Tasti c = PS_OPT; c.r2 = 255;
        s1.tieni(a, 3000); s2.tieni(b, 3000); s3.tieni(c, 3000);
        VERIFICA(s1.eventi.empty() && s2.eventi.empty() && s3.eventi.empty());
    }
    {   // spegnimento o riavvio con PS premuto: niente
        SimCombo s1, s2;
        Tasti a = SPEGNI; a.b9 = 0x01;
        Tasti b = RIAVVIA; b.b9 = 0x01;
        s1.tieni(a, T_COMBO_MS + 500); s2.tieni(b, T_COMBO_MS + 500);
        VERIFICA(s1.eventi.empty() && s2.eventi.empty() && !s1.avviso_visto && !s2.avviso_visto);
    }
    {   // azzera (controller disconnesso) durante una combinazione
        SimCombo s;
        s.tieni(SPEGNI, 3000);
        s.c.azzera();
        VERIFICA(!s.c.avviso_attivo());
        s.tieni(RIPOSO, 100);
        VERIFICA(s.eventi.empty());
    }
    VERIFICA(scegli_modo(true, true, 0, 0, true) == ModoLed::AVVISO);      // avviso vince a macchina accesa
    VERIFICA(scegli_modo(false, false, 0, 0xFFFFFFFFu, true) == ModoLed::SPENTO);
    VERIFICA(luminosita_permille(ModoLed::AVVISO, 50, 0) == 1000 && luminosita_permille(ModoLed::AVVISO, 150, 0) == 0);
}

void test_riavvio() {
    printf("[test] riavvio e spegnimento dal controller\n");
    {   // riavvio: GP8 basso 5 s senza disconnettere, poi riaccende
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        VERIFICA(s.a.riavvio_forzato(s.ora));
        VERIFICA(s.a.stato() == StatoMacchina::RIAVVIO && !s.az.gp8 && s.az.disconnessioni == 0);
        VERIFICA(!s.a.macchina_accesa() && s.a.ms_da_spegnimento(s.ora) == 0);   // anello: dissolvenza
        s.sensore = false;
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);                         // tasto ignorato
        s.a.controller_connesso(false, s.ora);                                   // connessioni ignorate
        s.passa(T_RIAVVIO_SPENTO_MS - 200);
        VERIFICA(s.a.stato() == StatoMacchina::RIAVVIO && !s.az.gp8);
        s.passa(300);
        VERIFICA(s.a.stato() == StatoMacchina::ACCENSIONE && s.az.gp8 && s.a.ms_da_accensione(s.ora) < 200);
        s.sensore = true;
        s.passa(200);
        VERIFICA(s.a.stato() == StatoMacchina::ACCESA && s.az.disconnessioni == 0);
    }
    {   // spegnimento dal controller: come il tasto tenuto 4 s
        SimAlim s;
        s.sensore = true;
        s.a.avvia(true, s.ora);
        VERIFICA(s.a.spegnimento_forzato(s.ora));
        VERIFICA(s.a.stato() == StatoMacchina::PAUSA && !s.az.gp8 && s.az.disconnessioni == 1);
    }
    {   // a macchina spenta o in accensione i comandi sono ignorati
        SimAlim s;
        s.a.avvia(false, s.ora);
        VERIFICA(!s.a.spegnimento_forzato(s.ora) && !s.a.riavvio_forzato(s.ora));
        s.a.evento_tasto(EventoTasto::PRESSIONE, s.ora);
        VERIFICA(!s.a.riavvio_forzato(s.ora) && s.a.stato() == StatoMacchina::ACCENSIONE);
    }
}

// --- Anello LED: aggiornamento del firmware ------------------------------------

void test_led_aggiornamento() {
    printf("[test] anello LED durante l'aggiornamento\n");
    VERIFICA(scegli_modo(true, true, 0, 0, true, true) == ModoLed::AGGIORNAMENTO);   // vince su tutto
    VERIFICA(scegli_modo(false, false, 0, 0xFFFFFFFFu, false, true) == ModoLed::AGGIORNAMENTO);
    VERIFICA(scegli_modo(true, false, T_BOOTING_MS, 0, false, false) == ModoLed::LIVE);
    VERIFICA(luminosita_permille(ModoLed::AGGIORNAMENTO, 100, 0) == 1000);
    VERIFICA(luminosita_permille(ModoLed::AGGIORNAMENTO, 600, 0) == 0);
    VERIFICA(luminosita_permille(ModoLed::AGGIORNAMENTO, 1100, 0) == 1000);
}

// --- Click del tasto BOOTSEL (letto ogni 100 ms) ------------------------------

struct SimClick {
    ContaClick c;
    uint32_t ora = 1000;
    std::vector<uint8_t> serie;
    void tieni(bool premuto, uint32_t ms) {
        for (uint32_t x = 0; x < ms; x += T_BOOTSEL_LETTURA_MS) {
            const uint8_t n = c.aggiorna(premuto, ora);
            if (n) serie.push_back(n);
            ora += T_BOOTSEL_LETTURA_MS;
        }
    }
};

void test_conta_click() {
    printf("[test] click del BOOTSEL\n");
    {   // un click: la serie si chiude dopo 600 ms
        SimClick s;
        s.tieni(true, 200);
        s.tieni(false, 500);
        VERIFICA(s.serie.empty());
        s.tieni(false, 300);
        VERIFICA(s.serie.size() == 1 && s.serie[0] == 1);
    }
    {   // tre click ravvicinati
        SimClick s;
        for (int i = 0; i < 3; i++) { s.tieni(true, 200); s.tieni(false, 300); }
        s.tieni(false, 1000);
        VERIFICA(s.serie.size() == 1 && s.serie[0] == 3);
    }
    {   // due click lontani: due serie da uno
        SimClick s;
        s.tieni(true, 200); s.tieni(false, 1500);
        s.tieni(true, 200); s.tieni(false, 1500);
        VERIFICA(s.serie.size() == 2 && s.serie[0] == 1 && s.serie[1] == 1);
    }
    {   // pressione lunga: nessun click, anche se seguita da altri click nella stessa serie
        SimClick s;
        s.tieni(true, 2000); s.tieni(false, 300);
        s.tieni(true, 200); s.tieni(false, 1000);
        VERIFICA(s.serie.empty());
        s.tieni(true, 200); s.tieni(false, 1000);       // la serie dopo vale di nuovo
        VERIFICA(s.serie.size() == 1 && s.serie[0] == 1);
    }
    {   // azzera a meta' serie
        SimClick s;
        s.tieni(true, 200); s.tieni(false, 200);
        s.c.azzera();
        s.tieni(false, 1000);
        VERIFICA(s.serie.empty());
    }
}

// --- Decisioni su flash, salvataggio e aggiornamento --------------------------

void test_politiche() {
    printf("[test] salvataggio differito, flag BOOTSEL, installazione\n");
    const uint32_t MAI = 0xFFFFFFFFu;
    // macchina spenta = SPENTA o PAUSA con GP26 basso
    VERIFICA(macchina_spenta(StatoMacchina::SPENTA, false) && macchina_spenta(StatoMacchina::PAUSA, false));
    VERIFICA(!macchina_spenta(StatoMacchina::SPENTA, true) && !macchina_spenta(StatoMacchina::ACCESA, false));
    VERIFICA(!macchina_spenta(StatoMacchina::RIAVVIO, false) && !macchina_spenta(StatoMacchina::ACCENSIONE, false));
    // salvataggio: mai con un controller, mai durante un setup BT o un riavvio forzato
    VERIFICA(!deve_salvare(true, false, 1, false, StatoMacchina::ACCESA, 60000, MAI));
    VERIFICA(!deve_salvare(true, true, 1, false, StatoMacchina::ACCESA, 60000, MAI));
    VERIFICA(!deve_salvare(true, false, 0, true, StatoMacchina::ACCESA, 60000, MAI));
    VERIFICA(!deve_salvare(true, false, 0, false, StatoMacchina::RIAVVIO, 60000, MAI));
    VERIFICA(deve_salvare(true, false, 0, false, StatoMacchina::ACCESA, T_SALVATAGGIO_ATTESA_MS, MAI));
    VERIFICA(!deve_salvare(true, false, 0, false, StatoMacchina::ACCESA, T_SALVATAGGIO_ATTESA_MS - 1, MAI));
    VERIFICA(deve_salvare(false, true, 0, false, StatoMacchina::PAUSA, 0, MAI));         // salva ora
    VERIFICA(!deve_salvare(false, false, 0, false, StatoMacchina::SPENTA, 60000, MAI));  // niente da salvare
    VERIFICA(!deve_salvare(true, false, 0, false, StatoMacchina::SPENTA, 60000, 500));   // fallito da poco
    VERIFICA(deve_salvare(true, false, 0, false, StatoMacchina::SPENTA, 60000, T_SALVATAGGIO_RIPROVA_MS));
    // flag BOOTSEL: solo se armato, host USB attivo da 1 s, BC250 spenta, nessun controller
    const uint32_t H = T_BOOTSEL_HOST_MS;
    VERIFICA(deve_entrare_in_bootsel(true, H, StatoMacchina::SPENTA, false, 0));
    VERIFICA(deve_entrare_in_bootsel(true, H, StatoMacchina::PAUSA, false, 0));
    VERIFICA(!deve_entrare_in_bootsel(true, H - 1, StatoMacchina::SPENTA, false, 0));   // host da poco
    VERIFICA(!deve_entrare_in_bootsel(true, 0, StatoMacchina::PAUSA, false, 0));        // bus sospeso
    VERIFICA(!deve_entrare_in_bootsel(false, H, StatoMacchina::SPENTA, false, 0));
    VERIFICA(!deve_entrare_in_bootsel(true, H, StatoMacchina::ACCESA, true, 0));
    VERIFICA(!deve_entrare_in_bootsel(true, H, StatoMacchina::ACCENSIONE, false, 0));
    VERIFICA(!deve_entrare_in_bootsel(true, H, StatoMacchina::SPENTA, true, 0));        // GP26 alto
    VERIFICA(!deve_entrare_in_bootsel(true, H, StatoMacchina::SPENTA, false, 1));
    // installazione: pronto, macchina spenta da 5 s, nessun controller
    VERIFICA(!deve_installare(false, StatoMacchina::PAUSA, false, 0, false, 60000, false));
    VERIFICA(!deve_installare(true, StatoMacchina::ACCESA, true, 0, false, 60000, false));
    VERIFICA(!deve_installare(true, StatoMacchina::PAUSA, false, 0, false, T_INSTALLA_DOPO_SPENTA_MS - 1, false));
    VERIFICA(deve_installare(true, StatoMacchina::PAUSA, false, 0, false, T_INSTALLA_DOPO_SPENTA_MS, false));
    VERIFICA(deve_installare(true, StatoMacchina::SPENTA, false, 0, false, 0, true));    // INSTALLA_ORA
    VERIFICA(!deve_installare(true, StatoMacchina::SPENTA, false, 1, false, 60000, true));
    VERIFICA(!deve_installare(true, StatoMacchina::RIAVVIO, false, 0, false, 60000, true));
    VERIFICA(!deve_installare(true, StatoMacchina::SPENTA, false, 0, true, 60000, true));
}

// --- Caricamento di un firmware -------------------------------------------------

void test_caricamento() {
    printf("[test] caricamento del firmware\n");
    const uint8_t sha[32] = {1, 2, 3};
    {   // percorso completo: 3 settori (l'ultimo parziale), verifica, pronto, installazione
        Caricamento c(2u * 1024 * 1024, 1000);
        VERIFICA(c.stato() == CAR_INATTIVO && !c.in_corso());
        VERIFICA(c.inizia(2 * PS250_SETTORE + 100, sha) == ERR_NESSUNO);
        VERIFICA(c.stato() == CAR_RICEZIONE && c.settori_totali() == 3 && c.in_corso());
        VERIFICA(c.sha256()[2] == 3 && c.dimensione() == 2 * PS250_SETTORE + 100);
        for (uint16_t i = 0; i < 3; i++) {
            VERIFICA(c.controlla_blocco(i, PS250_SETTORE) == ERR_NESSUNO && c.stato() == CAR_RICEZIONE);
            VERIFICA(c.controlla_blocco(i + 1, PS250_SETTORE) == ERR_SEQUENZA);
            VERIFICA(c.accetta_blocco(i, PS250_SETTORE) == ERR_NESSUNO);
            VERIFICA(c.controlla_blocco(i + 1, PS250_SETTORE) == ERR_OCCUPATO);
            VERIFICA(c.stato() == CAR_SCRITTURA && c.blocco_in_scrittura() == i);
            VERIFICA(c.accetta_blocco(i + 1, PS250_SETTORE) == ERR_OCCUPATO);   // il precedente non e' scritto
            VERIFICA(c.fine() == ERR_OCCUPATO);
            c.blocco_scritto(true);
            VERIFICA(c.settori_scritti() == i + 1 && c.stato() == CAR_RICEZIONE);
        }
        VERIFICA(c.accetta_blocco(3, PS250_SETTORE) == ERR_SEQUENZA);           // oltre la fine
        VERIFICA(c.fine() == ERR_NESSUNO && c.stato() == CAR_VERIFICA);
        VERIFICA(c.inizia(5000, sha) == ERR_OCCUPATO);                         // non durante la verifica
        c.verificato(ERR_NESSUNO);
        VERIFICA(c.stato() == CAR_PRONTO && !c.in_corso());
        c.installazione();
        VERIFICA(c.stato() == CAR_INSTALLAZIONE);
    }
    {   // dimensioni fuori dai limiti: rifiutate, stato invariato
        Caricamento c(10000, 2000);
        VERIFICA(c.inizia(1999, sha) == ERR_DIMENSIONE && c.stato() == CAR_INATTIVO);
        VERIFICA(c.inizia(10001, sha) == ERR_DIMENSIONE && c.stato() == CAR_INATTIVO);
        VERIFICA(c.inizia(10000, sha) == ERR_NESSUNO && c.settori_totali() == 3);
    }
    {   // blocchi fuori ordine o corti, FINE anticipata, blocco senza INIZIO
        Caricamento c(100000, 100);
        VERIFICA(c.accetta_blocco(0, PS250_SETTORE) == ERR_SEQUENZA);
        VERIFICA(c.inizia(3 * PS250_SETTORE, sha) == ERR_NESSUNO);
        VERIFICA(c.accetta_blocco(1, PS250_SETTORE) == ERR_SEQUENZA);
        VERIFICA(c.accetta_blocco(0, 100) == ERR_LUNGHEZZA);
        VERIFICA(c.fine() == ERR_SEQUENZA);
        VERIFICA(c.stato() == CAR_RICEZIONE);
    }
    {   // scrittura fallita, verifica fallita, annulla
        Caricamento c(100000, 100);
        c.inizia(PS250_SETTORE, sha);
        c.accetta_blocco(0, PS250_SETTORE);
        c.blocco_scritto(false);
        VERIFICA(c.stato() == CAR_ERRORE && c.codice_errore() == ERR_FLASH);
        VERIFICA(c.inizia(PS250_SETTORE, sha) == ERR_NESSUNO && c.codice_errore() == ERR_NESSUNO);  // si riparte
        c.accetta_blocco(0, PS250_SETTORE);
        c.blocco_scritto(true);
        c.fine();
        c.verificato(ERR_VERIFICA);
        VERIFICA(c.stato() == CAR_ERRORE && c.codice_errore() == ERR_VERIFICA);
        c.annulla();
        VERIFICA(c.stato() == CAR_INATTIVO && c.settori_totali() == 0);
        c.installazione();                                                      // non pronto: niente
        VERIFICA(c.stato() == CAR_INATTIVO);
    }
    {   // immagine RP2350: vettori e blocco IMAGE_DEF
        std::vector<uint8_t> img(8192, 0xFF);
        auto metti = [&](uint32_t pos, uint32_t v) {
            img[pos] = v & 0xFF; img[pos + 1] = (v >> 8) & 0xFF; img[pos + 2] = (v >> 16) & 0xFF; img[pos + 3] = v >> 24;
        };
        metti(0, 0x20082000u); metti(4, 0x1000015du); metti(312, 0xffffded3u); metti(328, 0xab123579u);
        VERIFICA(immagine_rp2350_valida(img.data(), 8192));
        VERIFICA(!immagine_rp2350_valida(img.data(), 4000));                   // troppo corta
        metti(4, 0x10000158u);                                                  // reset senza bit Thumb
        VERIFICA(!immagine_rp2350_valida(img.data(), 8192));
        metti(4, 0x10003001u);                                                  // reset fuori dall'immagine
        VERIFICA(!immagine_rp2350_valida(img.data(), 8192));
        metti(4, 0x1000015du); metti(0, 0x30000000u);                           // stack fuori dalla SRAM
        VERIFICA(!immagine_rp2350_valida(img.data(), 8192));
        metti(0, 0x20082000u); metti(312, 0);                                   // senza IMAGE_DEF
        VERIFICA(!immagine_rp2350_valida(img.data(), 8192));
        metti(312, 0xffffded3u); metti(328, 0);                                 // blocco senza fine
        VERIFICA(!immagine_rp2350_valida(img.data(), 8192));
    }
}

// --- Coda del log verso la UART ------------------------------------------------

template <uint32_t N>
std::string svuota(CodaUart<N> &c, size_t massimo = 1u << 20) {
    std::string s;
    char ch;
    while (s.size() < massimo && c.leggi(ch)) s += ch;
    return s;
}

void test_coda_uart() {
    printf("[test] coda del log verso la UART\n");
    {   // in ordine, anche a cavallo della fine dell'anello
        CodaUart<64> c;
        std::string atteso;
        for (int i = 0; i < 40; i++) {
            const std::string riga = "riga " + std::to_string(i) + "\r\n";
            c.scrivi(riga.c_str(), static_cast<int>(riga.size()));
            atteso += riga;
            if (i % 3 == 2) {
                VERIFICA(svuota(c) == atteso);
                atteso.clear();
            }
        }
        VERIFICA(svuota(c) == atteso);
        VERIFICA(c.livello() == 0);
        char ch;
        VERIFICA(!c.leggi(ch));
    }
    {   // piena: il pezzo che non ci sta si scarta intero e si conta
        CodaUart<64> c;
        const std::string a(60, 'a');
        c.scrivi(a.c_str(), 60);
        c.scrivi("0123456789", 10);                     // non ci sta: perso
        VERIFICA(c.persi() == 10);
        VERIFICA(c.livello() == 60);
        VERIFICA(svuota(c) == a);
        c.scrivi("ok\r\n", 4);                          // prima l'avviso, poi il pezzo
        VERIFICA(svuota(c) == "\r\n[... 10 caratteri di log persi]\r\nok\r\n");
        VERIFICA(c.persi() == 0);
    }
    {   // l'avviso non ci sta ancora: si continua a contare, niente righe a meta'
        CodaUart<64> c;
        const std::string a(50, 'a');
        c.scrivi(a.c_str(), 50);
        c.scrivi("0123456789abcdef", 16);               // perso (16)
        c.scrivi("xy", 2);                              // c'e' posto, ma prima va l'avviso: perso (18)
        VERIFICA(c.persi() == 18);
        VERIFICA(svuota(c, 10).size() == 10);           // la UART ne toglie solo 10: ancora niente posto
        c.scrivi("z", 1);
        VERIFICA(c.persi() == 19);
        svuota(c);
        c.scrivi("fine", 4);
        VERIFICA(svuota(c) == "\r\n[... 19 caratteri di log persi]\r\nfine");
    }
    {   // pezzi vuoti o negativi: niente
        CodaUart<64> c;
        c.scrivi("x", 0);
        c.scrivi("x", -1);
        VERIFICA(c.livello() == 0 && c.persi() == 0);
    }
}

} // namespace

// Restituisce il numero di controlli falliti.
int esegui_test_logica() {
    fallimenti = 0;
    controlli = 0;
    test_tasto();
    test_alimentazione();
    test_led();
    test_tempi_alimentazione();
    test_combo();
    test_riavvio();
    test_led_aggiornamento();
    test_conta_click();
    test_politiche();
    test_caricamento();
    test_coda_uart();
    printf("[test] %d controlli, %d falliti: %s\n", controlli, fallimenti, fallimenti ? "ERRORE" : "OK");
    return fallimenti;
}

#ifdef PB_TEST_HOST
int main() {
    return esegui_test_logica() ? 1 : 0;
}
#endif
