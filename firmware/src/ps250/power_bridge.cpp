//
// Power bridge BC250: collega tasto, sensore, PS_ON e dongle alla macchina a stati.
// Gira sul core 0 dentro il ciclo principale, senza attese bloccanti.
//

#include "power_bridge.h"

#include "audio_solo.h"
#include "combo_pad.h"
#include "led_tasto.h"
#include "log_ps250.h"
#include "pb_config.h"
#include "pb_dongle.h"
#include "slots.h"
#include "tasto.h"

#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "pico/time.h"

static uint32_t ora_ms() {
    return to_ms_since_boot(get_absolute_time());
}

// GP26 si legge in analogico (ADC0): con l'ingresso digitale disattivato il difetto E9 dei
// primi RP2350 (pull-down che non riesce a tenere bassa una linea libera) non ha effetto.
static uint16_t sensore_mv = 0;

static bool leggi_sensore() {
    adc_select_input(PIN_SENSORE - 26);
    sensore_mv = static_cast<uint16_t>(adc_read() * 3300u / 4095u);
#if defined(PS250_PROVA_BANCO) && PS250_PROVA_BANCO == 3
    sensore_mv = 3300;  // PROVA AL BANCO: Pico senza BC250, GP26 letto come alto (BC250 accesa)
#endif
    return sensore_mv > SOGLIA_SENSORE_MV;
}

static bool leggi_tasto() {
    return !gpio_get(PIN_TASTO); // pull-up: premuto = 0
}

static Tasto tasto;
static ComboPad combo[BT_MAX_SLOTS];
static uint32_t t_ultima_lettura_pad = 0;
static bool gp8 = false;
static bool sensore_alto = false;
static bool pad_trattenuti = false;   // riavvio forzato in corso: DS5-Linux-Bridge non spegne i pad
static ModoLed modo_led = ModoLed::SPENTO;

class AzioniHw final : public AzioniAlimentazione {
public:
    void ps_on(bool acceso) override {
        gpio_put(PIN_PS_ON, acceso);
        gp8 = acceso;
        ps250_log("%s", acceso ? "GP8 = 1 (alimentatore acceso)" : "GP8 = 0 (alimentatore in standby)");
    }

    void disconnetti_tutti() override {
        ps250_log("disconnetto tutti i controller (abbinamenti conservati)");
        pb_disconnetti_tutti();
    }

    void avvia_abbinamento() override {
        ps250_log("abbinamento: finestra di 30 s (Create + PS sul controller)");
        pb_avvia_abbinamento();
    }

    void click_singolo() override {
        ps250_log("click singolo: nessuna azione");
    }

    void stato_cambiato(StatoMacchina da, StatoMacchina a) override {
        ps250_log("stato %s -> %s", nome_stato(da), nome_stato(a));
        // Ogni cambio di stato annulla il gesto in corso; se il tasto e' tenuto
        // premuto, il suo rilascio non conta.
        tasto.ignora_fino_al_rilascio();
    }

    void log(const char *messaggio) override {
        ps250_log("%s", messaggio);
    }
};

static AzioniHw azioni;
static Alimentazione alimentazione(azioni);

static bool sensore_all_avvio = false;
static uint32_t t_ultima_lettura = 0;

// Eventi arrivati dal Bluetooth: li elaboro in pb_task(), fuori dai callback di BTstack.
static volatile bool conn_in_attesa = false;
static volatile bool conn_nuovo = false;

void pb_init_precoce() {
    led_tasto_init_precoce();

    adc_init();
    adc_gpio_init(PIN_SENSORE); // funzione analogica, ingresso digitale disattivato
#if PB_PULLDOWN_INTERNO
    gpio_pull_down(PIN_SENSORE);
#else
    gpio_disable_pulls(PIN_SENSORE);
#endif

    gpio_init(PIN_TASTO);
    gpio_set_dir(PIN_TASTO, GPIO_IN);
    gpio_pull_up(PIN_TASTO);

    busy_wait_us(200); // lascia assestare i pull

    // Avvio sicuro: se il Pico si e' riavviato con la BC250 accesa, GP8 torna
    // alto subito, prima di qualunque altra inizializzazione.
    sensore_all_avvio = leggi_sensore();
    gpio_init(PIN_PS_ON);
    gpio_set_drive_strength(PIN_PS_ON, GPIO_DRIVE_STRENGTH_8MA);
    gpio_put(PIN_PS_ON, sensore_all_avvio);
    gp8 = sensore_all_avvio;
    gpio_set_dir(PIN_PS_ON, GPIO_OUT);
}

void pb_init() {
    ps250_log("power bridge avviato: PS_ON=GP%u sensore=GP%u (ADC) tasto=GP%u anello=GP%u, %u controller al massimo",
              PIN_PS_ON, PIN_SENSORE, PIN_TASTO, PIN_LED_TASTO, static_cast<unsigned>(pb_slot_max()));
    led_tasto_init();

    const uint32_t ora = ora_ms();
    // Uso la lettura fatta in pb_init_precoce(): e' quella che ha deciso GP8.
    sensore_alto = sensore_all_avvio || leggi_sensore();
    alimentazione.avvia(sensore_alto, ora);
    t_ultima_lettura = ora;
}

void pb_controller_connesso(uint8_t slot, const uint8_t mac[6], bool nuovo) {
    ps250_log("controller connesso nello slot %u: %02X:%02X:%02X:%02X:%02X:%02X (%s)", slot,
              mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], nuovo ? "nuovo abbinamento" : "riconnessione");
    conn_nuovo = nuovo;
    conn_in_attesa = true;
    audio_solo_controller_connesso(slot);
}

void pb_controller_disconnesso(uint8_t slot, uint8_t motivo) {
    ps250_log("controller dello slot %u disconnesso (motivo 0x%02X)", slot, motivo);
    audio_solo_controller_disconnesso(slot);
}

// Riavvio forzato: i controller restano connessi mentre la BC250 e' senza corrente. Finito il
// riavvio (macchina di nuovo accesa, oppure spenta per un timeout) si torna al comportamento normale.
static void aggiorna_trattenuta() {
    if (pad_trattenuti && alimentazione.stato() != StatoMacchina::RIAVVIO &&
        alimentazione.stato() != StatoMacchina::ACCENSIONE) {
        pad_trattenuti = false;
        pb_trattieni_pad(false);
    }
}

static void leggi_combinazioni(uint32_t ora) {
    bool riavvio = false;
    for (uint8_t slot = 0; slot < BT_MAX_SLOTS; slot++) {
        if (!pb_pad_connesso(slot)) {
            combo[slot].azzera();
            continue;
        }
        uint8_t l2, r2, b8, b9;
        pb_leggi_tasti_pad(slot, l2, r2, b8, b9);
        const EventoCombo c = combo[slot].aggiorna(l2, r2, b8, b9, ora);
        if (c == EventoCombo::NESSUNO) continue;
        ps250_log("combinazione sul controller dello slot %u: %s", slot, nome_evento_combo(c));
        switch (c) {
            case EventoCombo::SPEGNIMENTO:
                alimentazione.spegnimento_forzato(ora);
                break;
            case EventoCombo::RIAVVIO:
                riavvio = true;
                break;
            case EventoCombo::SPEGNI_CONTROLLER:
                ps250_log("spengo il controller dello slot %u (la macchina resta com'e')", slot);
                pb_spegni_pad(slot);
                break;
            default:
                break;
        }
    }
    if (riavvio && alimentazione.riavvio_forzato(ora)) {
        pad_trattenuti = true;
        pb_trattieni_pad(true);
    }
}

void pb_blocca_accensione(bool bloccata) {
    alimentazione.blocca_accensione(bloccata);
}

void pb_task(bool aggiornamento, bool installazione) {
    const uint32_t ora = ora_ms();

    const EventoTasto ev = tasto.aggiorna(leggi_tasto(), ora);
    if (ev != EventoTasto::NESSUNO) {
        if (ev != EventoTasto::PRESSIONE) { // la sola pressione non si registra: meno log sulla UART
            ps250_log("tasto: %s (stato %s)", nome_evento_tasto(ev), nome_stato(alimentazione.stato()));
        }
        alimentazione.evento_tasto(ev, ora);
    }

    if (conn_in_attesa) {
        conn_in_attesa = false;
        alimentazione.controller_connesso(conn_nuovo, ora);
    }

    if (ora - t_ultima_lettura >= T_LETTURA_SENSORE_MS) {
        t_ultima_lettura = ora;
        sensore_alto = leggi_sensore();
        alimentazione.aggiorna(sensore_alto, ora);
        aggiorna_trattenuta();
    }

    // Combinazioni sul DualSense: lette ogni T_LETTURA_PAD_MS dal buffer del report gia'
    // ricevuto (nessuna modifica al percorso degli input, nessuna attesa).
    if (ora - t_ultima_lettura_pad >= T_LETTURA_PAD_MS) {
        t_ultima_lettura_pad = ora;
        leggi_combinazioni(ora);
    }

    bool avviso = false;
    for (const auto &c : combo) avviso = avviso || c.avviso_attivo();
    const ModoLed m = led_tasto_task(ora, alimentazione.macchina_accesa(), pb_finestra_abbinamento(),
                                     alimentazione.ms_da_accensione(ora), alimentazione.ms_da_spegnimento(ora),
                                     avviso, aggiornamento, installazione);
    if (m != modo_led) {
        modo_led = m;
        ps250_log("anello LED: %s", nome_modo_led(m));
    }
}

StatoMacchina pb_stato() { return alimentazione.stato(); }
bool pb_gp8() { return gp8; }
bool pb_sensore_alto() { return sensore_alto; }
uint16_t pb_sensore_mv() { return sensore_mv; }
ModoLed pb_modo_led() { return modo_led; }
bool pb_accensione_in_attesa() { return alimentazione.accensione_in_attesa(); }
bool pb_macchina_accesa() { return alimentazione.macchina_accesa(); }
uint32_t pb_ms_da_accensione() { return alimentazione.ms_da_accensione(ora_ms()); }
uint32_t pb_ms_da_spegnimento() { return alimentazione.ms_da_spegnimento(ora_ms()); }

bool pb_avviso_combinazione() {
    for (const auto &c : combo) {
        if (c.avviso_attivo()) return true;
    }
    return false;
}
