//
// PS250 - servizio USB per l'app (vedi servizio_usb.h e protocollo.h).
//

#include "servizio_usb.h"

#include <cstring>
#include <malloc.h>

#include "aggiornamento.h"
#include "audio.h"
#include "audio_solo.h"
#include "bt.h"
#include "config.h"
#include "log_ps250.h"
#include "pb_config.h"
#include "pb_dongle.h"
#include "power_bridge.h"
#include "protocollo.h"
#include "salvataggio.h"
#include "slots.h"
#include "state_mgr.h"
#include "usb.h"
#include "weblog.h"

#include "pico/cyw43_arch.h"
#include "pico/time.h"

extern bool spk_active; // main.cpp: l'host ha aperto l'altoparlante del DualSense

#ifndef PICO_PROGRAM_VERSION_STRING
#define PICO_PROGRAM_VERSION_STRING "sconosciuta"
#endif

static constexpr char BASE_DLB[] = "DS5-Linux-Bridge v2.3.0-beta.1";
static constexpr uint32_t T_APP_APERTA_MS = 5000; // stato chiesto da poco: l'app e' aperta

static uint8_t risposta[2304] __attribute__((aligned(4)));  // il registro e' il piu' grande (circa 2,1 KB)
static uint8_t dati[64] __attribute__((aligned(4)));        // dati dei comandi brevi
static uint8_t *destinazione = nullptr;                     // dove arrivano i dati della richiesta in corso
static uint8_t ultimo_errore = ERR_NESSUNO;
static uint8_t ultimo_comando = 0;

static uint32_t t_ultimo_stato = 0;
static uint32_t t_rssi = 0;
static uint32_t t_heap = 0;
static uint32_t heap_libero = 0;

// Azioni messe in coda dalle richieste e eseguite in servizio_usb_task().
static bool rich_led = false;
static bool rich_preamp = false;
static bool rich_abbina = false;
static bool rich_dimentica = false;
static bool rich_dimentica_tutti = false;
static bool rich_spegni_tutti = false;
static uint8_t rich_spegni_slot = 0;   // un bit per slot
static uint8_t mac_dimentica[BT_ADDR_LEN];

static uint32_t ora_ms() {
    return to_ms_since_boot(get_absolute_time());
}

static void segna_errore(uint8_t errore, uint8_t comando) {
    ultimo_errore = errore;
    ultimo_comando = comando;
    // "occupato" e "controller connesso" arrivano a raffica mentre l'app aspetta: non li registro.
    if (errore != ERR_OCCUPATO && errore != ERR_PAD_CONNESSO) {
        ps250_log("servizio USB: comando 0x%02X rifiutato (errore %u)", comando, errore);
    }
}

static const char *nome_impostazione(uint8_t id) {
    switch (id) {
        case IMP_POLLING:            return "polling";
        case IMP_MODELLO:            return "modello";
        case IMP_BUFFER_AUDIO:       return "buffer audio";
        case IMP_INATTIVITA_MIN:     return "inattivita'";
        case IMP_MAI_DISCONNETTERE:  return "mai disconnettere";
        case IMP_LED_PICO_SPENTO:    return "LED del Pico spento";
        case IMP_MULTI:              return "piu' controller";
        case IMP_TASTIERA_RISVEGLIO: return "tastiera di risveglio";
        case IMP_REGISTRO:           return "registro";
        case IMP_AMPLIFICAZIONE:     return "amplificazione altoparlante";
    }
    return "?";
}

// Config: 0 = predefinito, 1-8 = valore 0-7 (vedi config.h).
static uint8_t amplificazione(const Config_body &c) {
    const uint8_t v = c.ps250_amplificazione_altoparlante;
    return v == 0 ? PS250_AMPLIFICAZIONE_PREDEFINITA : static_cast<uint8_t>(v - 1);
}

void servizio_usb_applica_amplificazione() {
    state_imposta_preamp_altoparlante(amplificazione(get_config()));
}

static bool valore_impostazione(const Config_body &c, uint8_t id, uint16_t *valore) {
    switch (id) {
        case IMP_POLLING:            *valore = c.polling_rate_mode; return true;
        case IMP_MODELLO:            *valore = c.controller_mode; return true;
        case IMP_BUFFER_AUDIO:       *valore = c.audio_buffer_length; return true;
        case IMP_INATTIVITA_MIN:     *valore = c.inactive_time; return true;
        case IMP_MAI_DISCONNETTERE:  *valore = c.disable_inactive_disconnect; return true;
        case IMP_LED_PICO_SPENTO:    *valore = c.disable_pico_led; return true;
        case IMP_MULTI:              *valore = c.multi_enabled; return true;
        case IMP_TASTIERA_RISVEGLIO: *valore = c.wake_kbd_enabled; return true;
        case IMP_REGISTRO:           *valore = c.weblog_enabled; return true;
        case IMP_AMPLIFICAZIONE:     *valore = amplificazione(c); return true;
    }
    return false;
}

static bool bond_esiste(const uint8_t *mac) {
    uint8_t lista[4][BT_ADDR_LEN];
    const int n = bt_bond_list(lista, 4);
    for (int i = 0; i < n; i++) {
        if (memcmp(lista[i], mac, BT_ADDR_LEN) == 0) return true;
    }
    return false;
}

// --- letture ---------------------------------------------------------------------------

static uint16_t info(uint8_t *out) {
    InfoPs250 i{};
    memcpy(i.magic, "PS25", 4);
    i.protocollo = PS250_PROTOCOLLO;
    i.slot_max = pb_slot_max();
    i.capacita = CAP_FLAG_BOOTSEL | CAP_REGISTRO | CAP_RSSI;
    if (aggiornamento_capacita() > 0) i.capacita |= CAP_AGGIORNAMENTO_APP;
    if (aggiornamento_ab()) i.capacita |= CAP_AB;
    i.capacita |= CAP_AUDIO_SOLO;
    if (pb_slot_max() > 1) i.capacita |= CAP_MULTI;
    i.staging_max = aggiornamento_capacita();
    strncpy(i.versione, PICO_PROGRAM_VERSION_STRING, sizeof i.versione - 1);
    strncpy(i.base, BASE_DLB, sizeof i.base - 1);
    memcpy(out, &i, sizeof i);
    return sizeof i;
}

// silenzioso: lettura di sorveglianza (es. batteria dal plugin a menu chiuso). Non segna l'app
// come aperta, quindi non fa partire RSSI e heap.
static uint16_t stato(uint8_t *out, bool silenzioso) {
    if (!silenzioso) t_ultimo_stato = ora_ms();
    StatoPs250 s{};
    s.versione = 1;
    s.stato_macchina = static_cast<uint8_t>(pb_stato());
    s.gp8 = pb_gp8();
    s.modo_led = static_cast<uint8_t>(pb_modo_led());
    s.sensore_mv = pb_sensore_mv();
    s.flag_pb = (pb_avviso_combinazione() ? 1u : 0u) | (pb_finestra_abbinamento() ? 2u : 0u) |
                (pb_accensione_in_attesa() ? 4u : 0u);
    s.pad_connessi = static_cast<uint8_t>(pb_pad_connessi());
    s.ms_da_accensione = pb_ms_da_accensione();
    s.ms_da_spegnimento = pb_ms_da_spegnimento();
    s.uptime_s = to_ms_since_boot(get_absolute_time()) / 1000;
    s.usb_gamepad = usb_active_gamepad_slots();
    s.usb_flag = (tud_mounted() ? 1u : 0u) | (usb_host_suspended() ? 2u : 0u) | (usb_wake_kbd_active() ? 4u : 0u);
    s.audio_flag = (spk_active ? 1u : 0u) | (audio_mic_attivo() ? 2u : 0u) | (g_firmware_mic_muted ? 4u : 0u);
    s.salvataggio = salvataggio_in_sospeso() ? 1 : 0;
    s.aggiornamento = aggiornamento_flag_armato() ? 1 : 0;
    s.caricamento = aggiornamento_stato();
    s.heap_libero = heap_libero;
    const uint8_t n = pb_slot_max() < PS250_PAD_MAX ? pb_slot_max() : PS250_PAD_MAX;
    for (uint8_t slot = 0; slot < PS250_PAD_MAX; slot++) {
        PadPs250 &p = s.pad[slot];
        p.rssi = 127;
        if (slot >= n) continue;
        BtStatus st{};
        bt_get_status(slot, &st);
        if (!st.connected) continue;
        p.connesso = 1;
        p.modello = st.is_dse ? 1 : 0;
        p.batteria = st.battery_pct;
        p.flag = (st.battery_valid ? 1u : 0u) | (st.charging ? 2u : 0u);
        p.rssi = bt_rssi(slot);
        memcpy(p.mac, st.addr, sizeof p.mac);
    }
    memcpy(out, &s, sizeof s);
    return sizeof s;
}

static uint16_t impostazioni(uint8_t *out) {
    const Config_body &c = get_config();
    out[0] = PS250_N_IMPOSTAZIONI;
    uint16_t n = 1;
    for (uint8_t id = 1; id <= PS250_N_IMPOSTAZIONI; id++) {
        uint16_t valore = 0;
        valore_impostazione(c, id, &valore);
        VoceImpostazione v{};
        v.id = id;
        v.valore = valore;
        memcpy(out + n, &v, sizeof v);
        n += sizeof v;
    }
    return n;
}

static uint16_t abbinati(uint8_t *out) {
    uint8_t lista[4][BT_ADDR_LEN];
    const int quanti = bt_bond_list(lista, 4);
    out[0] = static_cast<uint8_t>(quanti);
    uint16_t n = 1;
    for (int i = 0; i < quanti; i++) {
        VoceAbbinato v{};
        memcpy(v.mac, lista[i], BT_ADDR_LEN);
        const char *nome = config_bond_name(lista[i]);
        if (nome) strncpy(v.nome, nome, sizeof v.nome - 1);
        v.slot = 0xFF;
        for (uint8_t slot = 0; slot < pb_slot_max(); slot++) {
            BtStatus st{};
            bt_get_status(slot, &st);
            if (st.connected && memcmp(st.addr, lista[i], BT_ADDR_LEN) == 0) v.slot = slot;
        }
        memcpy(out + n, &v, sizeof v);
        n += sizeof v;
    }
    return n;
}

static uint16_t registro(uint8_t *out, uint16_t capienza) {
    out[0] = weblog_enabled() ? 1 : 0;
    out[1] = 0;
    const int n = weblog_snapshot(reinterpret_cast<char *>(out + 4), capienza - 4);
    out[2] = static_cast<uint8_t>(n & 0xFF);
    out[3] = static_cast<uint8_t>(n >> 8);
    return static_cast<uint16_t>(4 + n);
}

static uint8_t rispondi(uint8_t comando, uint16_t indice, uint16_t *lunghezza) {
    switch (comando) {
        case CMD_INFO:         *lunghezza = info(risposta); return ERR_NESSUNO;
        case CMD_STATO:        *lunghezza = stato(risposta, (indice & STATO_SILENZIOSO) != 0); return ERR_NESSUNO;
        case CMD_IMPOSTAZIONI: *lunghezza = impostazioni(risposta); return ERR_NESSUNO;
        case CMD_ABBINATI:     *lunghezza = abbinati(risposta); return ERR_NESSUNO;
        case CMD_REGISTRO:     *lunghezza = registro(risposta, sizeof risposta); return ERR_NESSUNO;
        case CMD_ERRORE: {
            const ErroreRisposta e{ultimo_errore, ultimo_comando};
            memcpy(risposta, &e, sizeof e);
            *lunghezza = sizeof e;
            return ERR_NESSUNO;
        }
        case CMD_CARICAMENTO: {
            CaricamentoPs250 c{};
            aggiornamento_leggi(&c);
            memcpy(risposta, &c, sizeof c);
            *lunghezza = sizeof c;
            return ERR_NESSUNO;
        }
        case CMD_SLOT: {
            SlotPs250 s{};
            aggiornamento_leggi_slot(&s);
            memcpy(risposta, &s, sizeof s);
            *lunghezza = sizeof s;
            return ERR_NESSUNO;
        }
        case CMD_AUDIO_SOLO: {
            AudioSoloPs250 a{};
            audio_solo_leggi(a);
            memcpy(risposta, &a, sizeof a);
            *lunghezza = sizeof a;
            return ERR_NESSUNO;
        }
    }
    return ERR_COMANDO;
}

// --- scritture -------------------------------------------------------------------------

static uint8_t imposta(uint8_t id, uint16_t valore) {
    Config_body c = get_config();
    uint16_t attuale = 0;
    if (!valore_impostazione(c, id, &attuale)) return ERR_VALORE;
    const bool booleano = id >= IMP_MAI_DISCONNETTERE && id <= IMP_REGISTRO;
    if (booleano && valore > 1) return ERR_VALORE;
    switch (id) {
        case IMP_POLLING:            if (valore > 2) return ERR_VALORE; c.polling_rate_mode = valore; break;
        case IMP_MODELLO:            if (valore > 2) return ERR_VALORE; c.controller_mode = valore; break;
        case IMP_BUFFER_AUDIO:       if (valore < 16 || valore > 128) return ERR_VALORE;
                                     c.audio_buffer_length = valore; break;
        case IMP_INATTIVITA_MIN:     if (valore < 5 || valore > 60) return ERR_VALORE;
                                     c.inactive_time = valore; break;
        case IMP_MAI_DISCONNETTERE:  c.disable_inactive_disconnect = valore; break;
        case IMP_LED_PICO_SPENTO:    c.disable_pico_led = valore; break;
        case IMP_MULTI:              if (valore && pb_slot_max() < 2) return ERR_VALORE;
                                     c.multi_enabled = valore; break;
        case IMP_TASTIERA_RISVEGLIO: c.wake_kbd_enabled = valore; break;
        case IMP_REGISTRO:           c.weblog_enabled = valore; break;
        case IMP_AMPLIFICAZIONE:     if (valore > 7) return ERR_VALORE;
                                     c.ps250_amplificazione_altoparlante = static_cast<uint8_t>(valore + 1); break;
    }
    if (attuale == valore) return ERR_NESSUNO;
    config_imposta(c);
    // Effetti immediati: solo cambi di variabili; il cambio di descrittore USB lo fa
    // usb_variant_task() di DS5-Linux-Bridge nel ciclo principale.
    if (id == IMP_LED_PICO_SPENTO) rich_led = true;
    if (id == IMP_TASTIERA_RISVEGLIO) usb_request_wake_kbd(valore != 0);
    if (id == IMP_REGISTRO) weblog_set_enabled(valore != 0);
    if (id == IMP_AMPLIFICAZIONE) rich_preamp = true;
    salvataggio_segna_modifica();
    ps250_log("app: %s = %u (in flash appena nessun controller e' connesso)", nome_impostazione(id), valore);
    return ERR_NESSUNO;
}

static uint8_t predefinite() {
    const bool tastiera = get_config().wake_kbd_enabled;
    config_default();   // solo in RAM; gli abbinamenti restano, i loro nomi si azzerano
    if (tastiera) usb_request_wake_kbd(false);
    weblog_set_enabled(false);
    rich_led = true;
    rich_preamp = true;
    salvataggio_segna_modifica();
    ps250_log("app: impostazioni di fabbrica (in flash appena nessun controller e' connesso)");
    return ERR_NESSUNO;
}

static uint8_t rinomina(const uint8_t *buf) {
    char nome[CONFIG_BOND_NAME_LEN] = {};
    memcpy(nome, buf + BT_ADDR_LEN, CONFIG_BOND_NAME_LEN - 1);
    if (!bond_esiste(buf)) return ERR_NON_TROVATO;
    if (!config_set_bond_name(buf, nome)) return ERR_PIENO;
    salvataggio_segna_modifica();
    ps250_log("app: controller %02X:%02X:%02X:%02X:%02X:%02X rinominato \"%s\"",
              buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], nome);
    return ERR_NESSUNO;
}

// Lunghezza dei dati attesa per ogni scrittura (e dove riceverli).
static uint8_t prepara(uint8_t comando, uint16_t indice, uint16_t lunghezza) {
    uint16_t attesa = 0;
    destinazione = dati;
    switch (comando) {
        case CMD_IMPOSTA:       attesa = 2; break;
        case CMD_RINOMINA:      attesa = BT_ADDR_LEN + CONFIG_BOND_NAME_LEN; break;
        case CMD_DIMENTICA:     attesa = BT_ADDR_LEN; break;
        case CMD_CARICA_INIZIO: attesa = sizeof(CaricaInizio); break;
        case CMD_AUDIO_IMPOSTA: attesa = sizeof(ImpostazioniAudioSolo); break;
        case CMD_CARICA_BLOCCO: return aggiornamento_prepara_blocco(indice, lunghezza, &destinazione);
        case CMD_SALVA_ORA:
        case CMD_PREDEFINITE:
        case CMD_DIMENTICA_TUTTI:
        case CMD_ABBINA:
        case CMD_SPEGNI_PAD:
        case CMD_FLAG_AGGIORNAMENTO:
        case CMD_BOOTSEL_ORA:
        case CMD_CARICA_FINE:
        case CMD_CARICA_ANNULLA:
        case CMD_INSTALLA_ORA:
        case CMD_TORNA_PRECEDENTE:
        case CMD_AUDIO_ENTRA:
        case CMD_AUDIO_ESCI:    attesa = 0; break;
        default:                return ERR_COMANDO;
    }
    static_assert(BT_ADDR_LEN + CONFIG_BOND_NAME_LEN <= sizeof dati, "dati troppo piccolo");
    return lunghezza == attesa ? ERR_NESSUNO : ERR_LUNGHEZZA;
}

static uint8_t esegui(uint8_t comando, uint16_t indice, const uint8_t *buf, uint16_t lunghezza) {
    switch (comando) {
        case CMD_IMPOSTA:
            return imposta(static_cast<uint8_t>(indice), static_cast<uint16_t>(buf[0] | buf[1] << 8));
        case CMD_SALVA_ORA:
            if (pb_pad_connessi() > 0) return ERR_PAD_CONNESSO;
            salvataggio_forza();
            return ERR_NESSUNO;
        case CMD_PREDEFINITE:
            return predefinite();
        case CMD_RINOMINA:
            return rinomina(buf);
        case CMD_DIMENTICA:
            if (!bond_esiste(buf)) return ERR_NON_TROVATO;
            memcpy(mac_dimentica, buf, BT_ADDR_LEN);
            rich_dimentica = true;
            return ERR_NESSUNO;
        case CMD_DIMENTICA_TUTTI:
            rich_dimentica_tutti = true;
            return ERR_NESSUNO;
        case CMD_ABBINA:
            rich_abbina = true;
            return ERR_NESSUNO;
        case CMD_SPEGNI_PAD:
            if (indice == PS250_SLOT_TUTTI) rich_spegni_tutti = true;
            else if (indice < pb_slot_max()) rich_spegni_slot |= static_cast<uint8_t>(1u << indice);
            else return ERR_VALORE;
            return ERR_NESSUNO;
        case CMD_FLAG_AGGIORNAMENTO:
            if (indice > 1) return ERR_VALORE;
            aggiornamento_imposta_flag(indice != 0);
            return ERR_NESSUNO;
        case CMD_BOOTSEL_ORA:
            return aggiornamento_bootsel_ora();
        case CMD_CARICA_INIZIO: {
            CaricaInizio ci;
            memcpy(&ci, buf, sizeof ci);
            return aggiornamento_inizia(ci.dimensione, ci.sha256);
        }
        case CMD_CARICA_BLOCCO:
            return aggiornamento_blocco_ricevuto(indice, lunghezza);
        case CMD_CARICA_FINE:
            return aggiornamento_fine();
        case CMD_CARICA_ANNULLA:
            aggiornamento_annulla();
            return ERR_NESSUNO;
        case CMD_INSTALLA_ORA:
            return aggiornamento_installa_ora();
        case CMD_TORNA_PRECEDENTE:
            return aggiornamento_torna_precedente();
        case CMD_AUDIO_IMPOSTA: {
            ImpostazioniAudioSolo imp;
            memcpy(&imp, buf, sizeof imp);
            return audio_solo_imposta(imp);
        }
        case CMD_AUDIO_ENTRA:
            return audio_solo_entra();
        case CMD_AUDIO_ESCI:
            return audio_solo_esci();
    }
    return ERR_COMANDO;
}

// --- richiesta USB ---------------------------------------------------------------------

bool ps250_servizio_usb(uint8_t rhport, uint8_t fase, tusb_control_request_t const *r) {
    const uint8_t comando = static_cast<uint8_t>(r->wValue & 0xFF);
    const bool lettura = r->bmRequestType_bit.direction == TUSB_DIR_IN;

    if (fase == CONTROL_STAGE_SETUP) {
        if (r->wValue > 0xFF || lettura != (comando < 0x10)) {
            segna_errore(ERR_COMANDO, comando);
            return false;
        }
        if (lettura) {
            uint16_t n = 0;
            const uint8_t e = rispondi(comando, r->wIndex, &n);
            if (e != ERR_NESSUNO) {
                segna_errore(e, comando);
                return false;
            }
            if (n > r->wLength) n = r->wLength;
            return tud_control_xfer(rhport, r, risposta, n);
        }
        ultimo_errore = ERR_NESSUNO;
        if (r->wLength > PS250_DATI_MAX) {
            segna_errore(ERR_LUNGHEZZA, comando);
            return false;
        }
        uint8_t e = prepara(comando, r->wIndex, r->wLength);
        if (e == ERR_NESSUNO && r->wLength == 0) {
            e = esegui(comando, r->wIndex, nullptr, 0);
            if (e == ERR_NESSUNO) return tud_control_status(rhport, r);
        }
        if (e != ERR_NESSUNO) {
            segna_errore(e, comando);
            return false;
        }
        return tud_control_xfer(rhport, r, destinazione, r->wLength);
    }

    if (fase == CONTROL_STAGE_DATA && !lettura) {
        const uint8_t e = esegui(comando, r->wIndex, destinazione, r->wLength);
        if (e != ERR_NESSUNO) {
            segna_errore(e, comando);
            return false; // STALL della fase di stato: l'app vede l'errore
        }
    }
    return true;
}

// --- ciclo principale ------------------------------------------------------------------

void servizio_usb_task() {
    if (rich_led) {
        rich_led = false;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, !get_config().disable_pico_led && pb_pad_connessi() > 0);
    }
    if (rich_preamp) {
        // Sul core 0, fuori dalla richiesta USB: il pad lo riceve col prossimo report (subito, se
        // l'audio non e' in corso; altrimenti col prossimo pacchetto audio, che porta lo stato).
        rich_preamp = false;
        servizio_usb_applica_amplificazione();
        state_push_to_bt();
    }
    if (rich_abbina) {
        rich_abbina = false;
        ps250_log("app: abbinamento, finestra di 30 s (Create + PS sul controller)");
        pb_avvia_abbinamento();
    }
    if (rich_dimentica) {
        rich_dimentica = false;
        ps250_log("app: dimentico il controller %02X:%02X:%02X:%02X:%02X:%02X", mac_dimentica[0], mac_dimentica[1],
                  mac_dimentica[2], mac_dimentica[3], mac_dimentica[4], mac_dimentica[5]);
        config_clear_bond_name(mac_dimentica);
        salvataggio_segna_modifica();
        bt_bond_forget(mac_dimentica);   // BTstack scrive subito in flash (abbinamento + blacklist)
    }
    if (rich_dimentica_tutti) {
        rich_dimentica_tutti = false;
        ps250_log("app: dimentico tutti i controller");
        Config_body c = get_config();
        memset(c.bond_names, 0, sizeof c.bond_names);
        config_imposta(c);
        salvataggio_segna_modifica();
        bt_bond_forget_all();
    }
    if (rich_spegni_tutti) {
        rich_spegni_tutti = false;
        rich_spegni_slot = 0;
        ps250_log("app: spengo tutti i controller");
        bt_dualsense_power_off();
    }
    for (uint8_t slot = 0; rich_spegni_slot && slot < pb_slot_max(); slot++) {
        if (!(rich_spegni_slot & (1u << slot))) continue;
        rich_spegni_slot &= static_cast<uint8_t>(~(1u << slot));
        ps250_log("app: spengo il controller dello slot %u", slot);
        bt_slot_power_off(slot);
    }

    // RSSI e heap solo mentre l'app e' aperta (ha chiesto lo stato negli ultimi 5 s).
    const uint32_t ora = ora_ms();
    if (t_ultimo_stato == 0 || ora - t_ultimo_stato > T_APP_APERTA_MS) return;
    if (ora - t_rssi >= T_RSSI_MS) {
        t_rssi = ora;
        bt_richiedi_rssi();
    }
    if (heap_libero == 0 || ora - t_heap >= T_HEAP_MS) {
        t_heap = ora;
        extern char __StackLimit[], __bss_end__[];
        const int regione = static_cast<int>(__StackLimit - __bss_end__);
        const int usato = mallinfo().uordblks;
        heap_libero = regione > usato ? static_cast<uint32_t>(regione - usato) : 0;
    }
}
