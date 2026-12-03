//
// PS250 - aggiornamento del firmware senza premere BOOTSEL (vedi aggiornamento.h).
//
// Dalla 0.5.0 la flash (4 MB) ha una tabella delle partizioni e due slot (protocollo.h):
//   settore 0                tabella delle partizioni
//   [0x002000, 0x200000)     slot A
//   [0x202000, 0x3FC000)     slot B (collegato ad A: il bootrom sceglie fra i due)
//   -4 settori               configurazione (config.cpp)
//   -3, -2 settori           abbinamenti BTstack
//   -1 settore               cancellato dal bootrom a ogni caricamento UF2
//
// Il firmware nuovo si scrive nello slot che non sta girando, con versione e hash SHA-256 nel
// blocco IMAGE_DEF e il flag TBYB ("try before you buy"). L'installazione e' un riavvio "flash
// update" verso quello slot (circa 1 s, nessuna copia): il bootrom verifica l'hash e avvia il
// firmware nuovo IN PROVA. Il firmware nuovo si conferma (rom_explicit_buy) solo quando e' sano;
// se si blocca, si riavvia o manca la corrente prima, il bootrom torna a quello di prima, che e'
// ancora intatto nell'altro slot. Uno slot scritto a meta' ha l'hash sbagliato e non parte mai.
//
// Senza partizioni (firmware avviato "piatto", solo durante lo sviluppo) resta l'aggiornamento
// della 0.4: appoggio a 2 MB e copia sopra il firmware in esecuzione.
//

#include "aggiornamento.h"

#include <cstring>

#include "caricamento.h"
#include "config.h"
#include "flash_fisica.h"
#include "led_tasto.h"
#include "log_ps250.h"
#include "pb_config.h"
#include "pb_dongle.h"
#include "politiche.h"
#include "power_bridge.h"
#include "salvataggio.h"
#include "uart_asincrona.h"

#include "hardware/flash.h"
#include "hardware/pwm.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/qmi.h"
#include "hardware/structs/timer.h"
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "boot/picobin.h"
#include "boot/picoboot_constants.h"
#include "pico/btstack_flash_bank.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/sha256.h"
#include "pico/time.h"
#include "tusb.h"

static constexpr uint32_t APPOGGIO = 2u * 1024u * 1024u;   // solo senza partizioni
static constexpr uint32_t LIMITE = PICO_FLASH_SIZE_BYTES - 4u * FLASH_SECTOR_SIZE; // = configurazione
static constexpr uint32_t CAPACITA_PIATTA = LIMITE - APPOGGIO;
static constexpr uint32_t MINIMO = 64u * 1024u;
static constexpr uint32_t T_SENZA_BLOCCHI_MS = 60000; // caricamento abbandonato dall'app
static constexpr uint32_t PEZZO_VERIFICA = 64u * 1024u;
static_assert(APPOGGIO % FLASH_SECTOR_SIZE == 0, "appoggio non allineato");
static_assert(PS250_SETTORE == FLASH_SECTOR_SIZE, "blocco diverso dal settore di flash");
static_assert(PS250_PART_B_FINE == LIMITE, "lo slot B deve finire alla configurazione");
static_assert(PS250_IMMAGINE_MAX <= PS250_PART_A_FINE - PS250_PART_A_INIZIO, "slot A troppo piccolo");

// Il riavvio verso il firmware nuovo lascia un segno in scratch[1] del watchdog (scratch[0] e
// [2..3] sono di Wi-Fi e OTA di DS5-Linux-Bridge, spenti; [4..7] dell'SDK). Al riavvio successivo
// dice se il firmware nuovo e' partito oppure se il bootrom e' tornato a quello di prima.
// Si perde solo togliendo la corrente.
static constexpr uint32_t SEGNO = 0x50533200u;     // "PS2"
static constexpr uint32_t SEGNO_MASCHERA = 0xFFFFFF00u;
static constexpr uint32_t SEGNO_RIPRISTINO = 0x10u;

static Caricamento car(CAPACITA_PIATTA, MINIMO);
// Riceve i blocchi dall'USB, fa da appoggio in RAM per la copia (senza partizioni) e da spazio
// di lavoro per la conferma del firmware (rom_explicit_buy riscrive un settore).
static uint8_t settore[FLASH_SECTOR_SIZE] __attribute__((aligned(4)));
static uint32_t t_ultimo_blocco = 0;
static bool installa_subito = false;
static bool bootsel_subito = false;
static uint32_t t_host_attivo = 0;   // da quando un host USB e' attivo (0 = non attivo)
static uint32_t t_sensore_alto = 0;  // ultima volta che GP26 era alto

static pico_sha256_state_t sha;
static bool sha_attivo = false;
static uint32_t sha_pos = 0;

// --- slot --------------------------------------------------------------------------------
static ModoSlot modo = SLOT_SCONOSCIUTO;
static int8_t slot_attivo = -1;        // 0 = A, 1 = B
static uint32_t base_altro = 0;        // offset fisico dell'altro slot
static uint32_t fine_altro = 0;
static InfoImmagine io;                // questo firmware
static InfoImmagine altro;             // firmware nell'altro slot (riletto dopo ogni caricamento)
static bool in_prova = false;          // avviato in prova dal bootrom, non ancora confermato
static uint8_t esito = ESITO_NESSUNO;
static bool ritorno_armato = false;    // TORNA_PRECEDENTE: al prossimo spegnimento
static uint32_t t_avvio = 0;

static uint32_t ora_ms() {
    return to_ms_since_boot(get_absolute_time());
}

static const uint8_t *fisico(uint32_t offset) {
    return static_cast<const uint8_t *>(PS250_FLASH_FISICA(offset));
}

static uint32_t base_scrittura() {
    return modo == SLOT_AB ? base_altro : APPOGGIO;
}

// --- avvio: partizioni, slot attivo, prova ---------------------------------------------------

// Legge dal bootrom la tabella delle partizioni e controlla che sia quella di PS250.
// Risposta: [0] flag supportati; PT_INFO_PT_INFO = 3 parole ([1] byte 0 numero di partizioni,
// byte 1 tabella presente; [2], [3] spazio non partizionato); poi 2 parole per partizione
// (posizione, flag). Verificato al banco: con 2 parole per PT_INFO tutto risultava sfasato.
static bool tabella_ps250() {
    uint32_t buf[1 + 3 + 2 * 16] = {};
    const int n = rom_get_partition_table_info(buf, sizeof buf / sizeof buf[0],
                                               PT_INFO_PT_INFO | PT_INFO_PARTITION_LOCATION_AND_FLAGS);
    if (n < 4 || buf[0] != (PT_INFO_PT_INFO | PT_INFO_PARTITION_LOCATION_AND_FLAGS)) {
        ps250_log("slot: tabella delle partizioni non leggibile (%d)", n);
        return false;
    }
    const uint32_t partizioni = buf[1] & 0xFFu;
    const bool presente = (buf[1] >> 8) & 0xFFu;
    if (!presente || partizioni < 2 || n < static_cast<int>(4 + 2 * partizioni)) {
        ps250_log("slot: %lu partizioni, ne servono 2", static_cast<unsigned long>(partizioni));
        return false;
    }
    auto inizio = [](uint32_t loc) { return ((loc >> PICOBIN_PARTITION_LOCATION_FIRST_SECTOR_LSB) & 0x1FFFu) * FLASH_SECTOR_SIZE; };
    auto fine = [](uint32_t loc) { return (((loc >> PICOBIN_PARTITION_LOCATION_LAST_SECTOR_LSB) & 0x1FFFu) + 1) * FLASH_SECTOR_SIZE; };
    const uint32_t a = buf[4], b = buf[6], flag_b = buf[7];
    const uint32_t link_tipo = (flag_b & PICOBIN_PARTITION_FLAGS_LINK_TYPE_BITS) >> PICOBIN_PARTITION_FLAGS_LINK_TYPE_LSB;
    const uint32_t link_val = (flag_b & PICOBIN_PARTITION_FLAGS_LINK_VALUE_BITS) >> PICOBIN_PARTITION_FLAGS_LINK_VALUE_LSB;
    const bool ok = inizio(a) == PS250_PART_A_INIZIO && fine(a) == PS250_PART_A_FINE &&
                    inizio(b) == PS250_PART_B_INIZIO && fine(b) == PS250_PART_B_FINE &&
                    link_tipo == PICOBIN_PARTITION_FLAGS_LINK_TYPE_A_PARTITION && link_val == 0;
    if (!ok) {
        ps250_log("slot: partizioni diverse da quelle di PS250 (A %06lx-%06lx, B %06lx-%06lx)",
                  static_cast<unsigned long>(inizio(a)), static_cast<unsigned long>(fine(a)),
                  static_cast<unsigned long>(inizio(b)), static_cast<unsigned long>(fine(b)));
    }
    return ok;
}

static void rileggi_altro() {
    if (modo != SLOT_AB) {
        altro = InfoImmagine{};
        return;
    }
    altro = leggi_info_immagine(fisico(base_altro), fine_altro - base_altro);
}

void aggiornamento_init() {
    t_avvio = ora_ms();
    boot_info_t bi{};
    const bool info = rom_get_boot_info(&bi);
    const uint32_t segno = watchdog_hw->scratch[1];
    watchdog_hw->scratch[1] = 0;

    if (!info) {
        ps250_log("slot: informazioni di avvio non disponibili, aggiornamento spento");
        return;
    }
    if (bi.partition < 0) {
        modo = SLOT_PIATTO;
        car.imposta_capacita(CAPACITA_PIATTA);
        io = leggi_info_immagine(fisico(0), APPOGGIO);
        ps250_log("slot: firmware senza partizioni (avvio piatto)");
        return;
    }
    if (bi.partition > 1 || !tabella_ps250()) {
        ps250_log("slot: avviato dalla partizione %d, aggiornamento spento", bi.partition);
        return;
    }
    modo = SLOT_AB;
    slot_attivo = bi.partition;
    base_altro = slot_attivo == 0 ? PS250_PART_B_INIZIO : PS250_PART_A_INIZIO;
    fine_altro = slot_attivo == 0 ? PS250_PART_B_FINE : PS250_PART_A_FINE;
    car.imposta_capacita(PS250_IMMAGINE_MAX);
    const uint32_t base_io = slot_attivo == 0 ? PS250_PART_A_INIZIO : PS250_PART_B_INIZIO;
    io = leggi_info_immagine(fisico(base_io), PS250_IMMAGINE_MAX);
    rileggi_altro();
    in_prova = (bi.tbyb_and_update_info & BOOT_TBYB_AND_UPDATE_FLAG_BUY_PENDING) != 0;

    if ((segno & SEGNO_MASCHERA) == SEGNO) {
        const int8_t obiettivo = static_cast<int8_t>(segno & 1u);
        if (obiettivo != slot_attivo) esito = ESITO_TORNATO;
        else if (segno & SEGNO_RIPRISTINO) esito = ESITO_RIPRISTINATO;
        else if (in_prova) esito = ESITO_IN_PROVA;
        if (in_prova) watchdog_hw->scratch[1] = segno;  // se la prova fallisce lo legge il firmware vecchio
    } else if (in_prova) {
        esito = ESITO_IN_PROVA;  // avviato in prova da un caricamento UF2 col BOOTSEL
    }

    ps250_log("slot: in esecuzione lo slot %c, versione %u.%u%s; nell'altro slot %s%u.%u%s",
              slot_attivo == 0 ? 'A' : 'B', io.major, io.minor, in_prova ? " IN PROVA" : "",
              altro.trovata ? "" : "niente ", altro.major, altro.minor, altro.tbyb ? " (da confermare)" : "");
    if (esito == ESITO_TORNATO) {
        ps250_log("aggiornamento: il firmware nuovo NON si e' confermato, il bootrom e' tornato a questo");
    }
    if (in_prova) {
        ps250_log("aggiornamento: firmware nuovo in prova, accensione della BC250 in attesa della conferma");
        pb_blocca_accensione(true);
    }
}

// --- conferma del firmware in prova -------------------------------------------------------------

// Abbinamenti BTstack leggibili: almeno uno dei due banchi ha l'intestazione "BTstack" (BTstack
// formatta il banco 0 all'avvio se sono tutti e due vuoti). Se il firmware leggesse la flash
// all'indirizzo sbagliato, qui se ne accorge prima di confermarsi.
static bool banchi_btstack_validi() {
    for (uint32_t b = 0; b < 2; b++) {
        if (memcmp(fisico(PICO_FLASH_BANK_STORAGE_OFFSET + b * (PICO_FLASH_BANK_TOTAL_SIZE / 2u)), "BTstack", 7) == 0) {
            return true;
        }
    }
    return false;
}

static void gestisci_prova() {
    if (!in_prova) return;
#if defined(PS250_PROVA_BANCO) && PS250_PROVA_BANCO == 2
    ps250_log("PROVA AL BANCO: firmware in prova bloccato, deve scattare il watchdog");
    uart_asincrona_svuota_tutto();
    while (true) tight_loop_contents();
#endif
    bool sano = pb_bt_pronto() && tud_inited() && banchi_btstack_validi();
#if defined(PS250_PROVA_BANCO) && PS250_PROVA_BANCO == 1
    sano = false;  // PROVA AL BANCO: non si conferma mai
#endif
    const bool accensione = pb_accensione_in_attesa() || pb_macchina_accesa();
    const bool libera = flash_libera(pb_pad_connessi(), pb_setup_bt(), pb_stato());
    switch (decidi_conferma(sano, ora_ms() - t_avvio, accensione, libera)) {
        case Conferma::ASPETTA:
            return;
        case Conferma::CONFERMA: {
            // Il modo di lettura della flash (QMI finestra 0) lo sceglie il bootrom all'avvio;
            // explicit_buy scrive un settore: si registra se lo lascia com'era (velocita' del codice in flash).
            const uint32_t qmi_prima[3] = {qmi_hw->m[0].timing, qmi_hw->m[0].rcmd, qmi_hw->m[0].rfmt};
            const int rc = rom_explicit_buy(settore, sizeof settore);
            const uint32_t qmi_dopo[3] = {qmi_hw->m[0].timing, qmi_hw->m[0].rcmd, qmi_hw->m[0].rfmt};
            // explicit_buy spegne il watchdog: il ciclo principale lo nutre ma non lo riaccende.
            watchdog_enable(1000, true);
            if (rc != 0) {
                ps250_log("aggiornamento: conferma del firmware FALLITA (%d), riavvio: torna quello di prima", rc);
                uart_asincrona_svuota_tutto();
                watchdog_reboot(0, 0, 10);
                while (true) tight_loop_contents();
            }
            in_prova = false;
            esito = ESITO_CONFERMATO;
            watchdog_hw->scratch[1] = 0;
            rileggi_altro();
            ps250_log("aggiornamento: firmware %u.%u CONFERMATO (%lu ms dall'avvio)", io.major, io.minor,
                      static_cast<unsigned long>(ora_ms() - t_avvio));
            ps250_log("aggiornamento: QMI timing/rcmd/rfmt %08lx/%08lx/%08lx -> %08lx/%08lx/%08lx (%s)",
                      static_cast<unsigned long>(qmi_prima[0]), static_cast<unsigned long>(qmi_prima[1]),
                      static_cast<unsigned long>(qmi_prima[2]), static_cast<unsigned long>(qmi_dopo[0]),
                      static_cast<unsigned long>(qmi_dopo[1]), static_cast<unsigned long>(qmi_dopo[2]),
                      memcmp(qmi_prima, qmi_dopo, sizeof qmi_prima) == 0 ? "invariato" : "CAMBIATO");
            pb_blocca_accensione(false);
            return;
        }
        case Conferma::RINUNCIA:
            ps250_log("aggiornamento: firmware nuovo non sano dopo %lu s, riavvio: torna quello di prima",
                      static_cast<unsigned long>(T_CONFERMA_MAX_MS / 1000));
            uart_asincrona_svuota_tutto();
            watchdog_reboot(0, 0, 10);
            while (true) tight_loop_contents();
    }
}

// --- scrittura in flash -------------------------------------------------------------

struct Scrittura {
    uint32_t offset;
    const uint8_t *dati;
};

static void scrivi_op(void *param) {
    const auto *w = static_cast<const Scrittura *>(param);
    flash_range_erase(w->offset, FLASH_SECTOR_SIZE);
    flash_range_program(w->offset, w->dati, FLASH_SECTOR_SIZE);
}

// Come config_save(): core 1 parcheggiato e interrupt spenti durante la scrittura, con
// qualche tentativo se il core 1 non si ferma in tempo. Poi rilettura di controllo.
static bool scrivi_settore(uint32_t offset, const uint8_t *dati) {
    Scrittura w{offset, dati};
    int rc = PICO_ERROR_TIMEOUT;
    for (int tentativo = 0; tentativo < 3 && rc != PICO_OK; tentativo++) {
        rc = flash_safe_execute(scrivi_op, &w, 1000);
    }
    if (rc != PICO_OK) return false;
    return memcmp(fisico(offset), dati, FLASH_SECTOR_SIZE) == 0;
}

static void scrivi_blocco() {
    const uint16_t i = car.blocco_in_scrittura();
    const bool ok = scrivi_settore(base_scrittura() + static_cast<uint32_t>(i) * FLASH_SECTOR_SIZE, settore);
    car.blocco_scritto(ok);
    if (!ok) ps250_log("aggiornamento: scrittura del blocco %u FALLITA", i);
}

// --- verifica ------------------------------------------------------------------------

static void ferma_verifica() {
    if (sha_attivo) {
        pico_sha256_cleanup(&sha);
        sha_attivo = false;
    }
}

// SHA-256 hardware dell'RP2350, a pezzi da 64 KB per non tenere fermo il ciclo principale.
static void passo_verifica() {
    const uint8_t *base = fisico(base_scrittura());
    const uint32_t dim = car.dimensione();
    if (!sha_attivo) {
        if (pico_sha256_try_start(&sha, SHA256_BIG_ENDIAN, false) != PICO_OK) return; // riprovo al giro dopo
        sha_attivo = true;
        sha_pos = 0;
    }
    const uint32_t n = dim - sha_pos < PEZZO_VERIFICA ? dim - sha_pos : PEZZO_VERIFICA;
    pico_sha256_update_blocking(&sha, base + sha_pos, n);
    sha_pos += n;
    if (sha_pos < dim) return;

    sha256_result_t calcolato;
    pico_sha256_finish(&sha, &calcolato);
    sha_attivo = false;
    uint8_t e = ERR_NESSUNO;
    if (memcmp(calcolato.bytes, car.sha256(), sizeof calcolato.bytes) != 0) {
        e = ERR_VERIFICA;
    } else if (modo == SLOT_AB) {
        const InfoImmagine nuova = leggi_info_immagine(base, dim);
        if (!immagine_ab_valida(nuova, dim, fine_altro - base_altro)) e = ERR_IMMAGINE;
    } else if (!immagine_rp2350_valida(base, dim)) {
        e = ERR_IMMAGINE;
    }
    car.verificato(e);
    rileggi_altro();
    if (e == ERR_NESSUNO) {
        ps250_log("aggiornamento: firmware nuovo %u.%u verificato (%lu byte), si installa allo spegnimento della BC250",
                  altro.major, altro.minor, static_cast<unsigned long>(dim));
    } else {
        ps250_log("aggiornamento: verifica FALLITA (%s)", e == ERR_VERIFICA ? "SHA-256 diverso"
                  : modo == SLOT_AB ? "non e' un firmware PS250 con hash, versione e prova (TBYB)"
                                    : "non e' un firmware RP2350");
    }
}

// --- installazione -----------------------------------------------------------------

// Slot A/B: riavvio "flash update" verso l'altro slot. Il bootrom verifica l'hash e avvia il
// firmware nuovo in prova; se l'hash non torna avvia di nuovo questo.
static void installa_ab(bool ripristino) {
    const uint32_t obiettivo = slot_attivo == 0 ? 1u : 0u;
    car.installazione();
    ps250_log("aggiornamento: %s nello slot %c (riavvio). Non togliere la corrente finche' l'anello lampeggia",
              ripristino ? "TORNO al firmware" : "AVVIO il firmware nuovo", obiettivo == 0 ? 'A' : 'B');
    uart_asincrona_svuota_tutto();
    watchdog_hw->scratch[1] = SEGNO | (ripristino ? SEGNO_RIPRISTINO : 0u) | obiettivo;
    const int rc = rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE | REBOOT2_FLAG_NO_RETURN_ON_SUCCESS, 10,
                              XIP_BASE + base_altro, 0);
    // Arriva qui solo se il bootrom rifiuta il riavvio.
    watchdog_hw->scratch[1] = 0;
    ritorno_armato = false;
    car.errore(ERR_FLASH);
    ps250_log("aggiornamento: riavvio rifiutato dal bootrom (%d)", rc);
}

// Senza partizioni: copia l'appoggio sopra il firmware in esecuzione. Tutto quello che tocca
// deve stare in RAM: flash_range_erase/program sono gia' in RAM nell'SDK; la copia e' un ciclo
// con letture volatile, cosi' il compilatore non lo trasforma in una chiamata a memcpy (in
// flash). L'anello continua i 3 lampi scrivendo direttamente il PWM (funzioni inline).
// Il riavvio finale e' un TRIGGER diretto del watchdog. Interrupt spenti dal chiamante.
static void __attribute__((noreturn)) __no_inline_not_in_flash_func(copia_e_riavvia)(
        uint32_t *ram, uint32_t dimensione, volatile uint32_t *pwm_cc, uint32_t pwm_shift) {
    for (uint32_t off = 0; off < dimensione; off += FLASH_SECTOR_SIZE) {
        const uint32_t f = (timer_hw->timerawl / 1000u) % T_CICLO_INSTALLAZIONE_MS;
        const bool acceso = f < 6u * T_LAMPO_INSTALLAZIONE_MS && (f / T_LAMPO_INSTALLAZIONE_MS) % 2u == 0;
        const uint32_t livello = acceso ? 0u : 1000u;  // attivo basso: 0 = acceso
        *pwm_cc = (*pwm_cc & ~(0xFFFFu << pwm_shift)) | (livello << pwm_shift);
        const volatile uint32_t *da = reinterpret_cast<const volatile uint32_t *>(XIP_BASE + APPOGGIO + off);
        for (uint32_t k = 0; k < FLASH_SECTOR_SIZE / 4; k++) ram[k] = da[k];
        flash_range_erase(off, FLASH_SECTOR_SIZE);
        flash_range_program(off, reinterpret_cast<const uint8_t *>(ram), FLASH_SECTOR_SIZE);
    }
    watchdog_hw->ctrl = WATCHDOG_CTRL_TRIGGER_BITS;
    while (true) {
        tight_loop_contents();
    }
}

static void installa_piatto() {
    const uint32_t dim = car.dimensione();
    const uint32_t copia = (dim + FLASH_SECTOR_SIZE - 1) & ~(FLASH_SECTOR_SIZE - 1);
    car.installazione();
    ps250_log("aggiornamento: INSTALLO il firmware nuovo (%lu byte). Non togliere corrente finche' l'anello "
              "lampeggia (circa 15 s)", static_cast<unsigned long>(dim));
    uart_asincrona_svuota_tutto();

    // Da qui non si torna indietro: core 1 fermo (non deve leggere la flash), watchdog spento
    // (la copia dura piu' del suo periodo), riavvio completo del chip al TRIGGER (scratch[4] = 0:
    // il bootrom fa l'avvio normale dalla flash, cioe' nel firmware nuovo).
    const uint slice = pwm_gpio_to_slice_num(PIN_LED_TASTO);
    volatile uint32_t *pwm_cc = &pwm_hw->slice[slice].cc;
    const uint32_t pwm_shift = pwm_gpio_to_channel(PIN_LED_TASTO) == PWM_CHAN_B ? PWM_CH0_CC_B_LSB : PWM_CH0_CC_A_LSB;
    multicore_reset_core1();
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    watchdog_hw->scratch[4] = 0;
    hw_set_bits(&psm_hw->wdsel, PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS));
    save_and_disable_interrupts();
    copia_e_riavvia(reinterpret_cast<uint32_t *>(settore), copia, pwm_cc, pwm_shift);
}

// --- bootloader -----------------------------------------------------------------------

static void entra_in_bootsel(const char *motivo) {
    ps250_log("entro nella modalita' aggiornamento (BOOTSEL): %s", motivo);
    if (get_config().ps250_aggiorna_al_collegamento) {
        // Il flag si azzera PRIMA del salto: il caricamento UF2 non tocca la configurazione e
        // il firmware nuovo, ricollegato a un PC a BC250 spenta, rientrerebbe nel bootloader.
        Config_body c = get_config();
        c.ps250_aggiorna_al_collegamento = 0;
        config_imposta(c);
        if (!config_save()) ps250_log("attenzione: flag di aggiornamento NON azzerato in flash");
    }
    uart_asincrona_svuota_tutto();
    reset_usb_boot(0, 0);
}

// --- ciclo principale ------------------------------------------------------------------

static bool da_installare() {
    return car.stato() == CAR_PRONTO || ritorno_armato;
}

void aggiornamento_task() {
    gestisci_prova();

    const int pad = pb_pad_connessi();
    const bool setup = pb_setup_bt();
    const StatoMacchina st = pb_stato();
    const bool libera = flash_libera(pad, setup, st);

    if (car.stato() == CAR_SCRITTURA && libera) {
        scrivi_blocco();
        t_ultimo_blocco = ora_ms();
    }
    if (car.stato() == CAR_VERIFICA && libera) {
        passo_verifica();
    }
    if (car.stato() == CAR_RICEZIONE && ora_ms() - t_ultimo_blocco > T_SENZA_BLOCCHI_MS) {
        ps250_log("aggiornamento: caricamento interrotto (nessun blocco da %lu s)",
                  static_cast<unsigned long>(T_SENZA_BLOCCHI_MS / 1000));
        car.errore(ERR_SEQUENZA);
    }

    const bool sensore = pb_sensore_alto();
    const uint32_t ora = ora_ms();
    if (sensore || t_sensore_alto == 0) t_sensore_alto = ora ? ora : 1;

    if (bootsel_subito) {
        bootsel_subito = false;
#if defined(PS250_PROVA_BANCO) && PS250_PROVA_BANCO == 3
        if (pad == 0) entra_in_bootsel("richiesta dall'app (banco: anche a BC250 accesa)");
#else
        if (pad == 0 && macchina_spenta(st, sensore)) entra_in_bootsel("richiesta dall'app");
#endif
    }
    // Host attivo = configurato e NON sospeso: spenta la BC250 il dispositivo resta configurato
    // ma con il bus sospeso, e non deve contare come "collegato a un altro computer".
    if (tud_mounted() && !tud_suspended()) {
        if (t_host_attivo == 0) t_host_attivo = ora ? ora : 1;
    } else {
        t_host_attivo = 0;
    }
    const uint32_t ms_host = t_host_attivo ? ora - t_host_attivo : 0;
    if (deve_entrare_in_bootsel(aggiornamento_flag_armato(), ms_host, st, sensore, pad)) {
        entra_in_bootsel("flag armato e collegato a un computer con la BC250 spenta");
    }

    // Le impostazioni cambiate si salvano prima: il riavvio le perderebbe.
    if (!in_prova && !salvataggio_in_sospeso() &&
        deve_installare(da_installare(), st, sensore, pad, setup, pb_ms_da_spegnimento(), ora - t_sensore_alto)) {
        if (modo == SLOT_AB) installa_ab(ritorno_armato && car.stato() != CAR_PRONTO);
        else if (modo == SLOT_PIATTO && car.stato() == CAR_PRONTO) installa_piatto();
    }
    installa_subito = false;
}

// --- servizio USB ----------------------------------------------------------------------

uint8_t aggiornamento_inizia(uint32_t dimensione, const uint8_t sha256[32]) {
    if (modo == SLOT_SCONOSCIUTO) return ERR_SLOT;
    if (in_prova) return ERR_IN_PROVA;
    if (pb_pad_connessi() > 0) return ERR_PAD_CONNESSO;
    ferma_verifica();
    const uint8_t e = car.inizia(dimensione, sha256);
    if (e == ERR_NESSUNO) {
        ritorno_armato = false;  // l'altro slot sta per essere riscritto
        t_ultimo_blocco = ora_ms();
        ps250_log("aggiornamento: ricevo un firmware nuovo di %lu byte (%u blocchi) %s",
                  static_cast<unsigned long>(dimensione), car.settori_totali(),
                  modo == SLOT_AB ? (slot_attivo == 0 ? "nello slot B" : "nello slot A") : "nell'appoggio");
    }
    return e;
}

uint8_t aggiornamento_prepara_blocco(uint16_t indice, uint16_t lunghezza, uint8_t **destinazione) {
    if (pb_pad_connessi() > 0) return ERR_PAD_CONNESSO;
    const uint8_t e = car.controlla_blocco(indice, lunghezza);
    if (e == ERR_NESSUNO) *destinazione = settore;
    return e;
}

uint8_t aggiornamento_blocco_ricevuto(uint16_t indice, uint16_t lunghezza) {
    t_ultimo_blocco = ora_ms();
    return car.accetta_blocco(indice, lunghezza);
}

uint8_t aggiornamento_fine() {
    const uint8_t e = car.fine();
    if (e == ERR_NESSUNO) ps250_log("aggiornamento: tutti i blocchi scritti, verifico");
    return e;
}

void aggiornamento_annulla() {
    ferma_verifica();
    if (car.stato() != CAR_INATTIVO || ritorno_armato) ps250_log("aggiornamento: annullato");
    car.annulla();
    ritorno_armato = false;
}

uint8_t aggiornamento_installa_ora() {
    if (!da_installare()) return ERR_NON_PRONTO;
    if (!macchina_spenta(pb_stato(), pb_sensore_alto())) return ERR_BC250_ACCESA;
    if (pb_pad_connessi() > 0) return ERR_PAD_CONNESSO;
    installa_subito = true;
    return ERR_NESSUNO;
}

uint8_t aggiornamento_torna_precedente() {
    if (modo != SLOT_AB) return ERR_SLOT;
    if (in_prova) return ERR_IN_PROVA;
    if (car.in_corso()) return ERR_OCCUPATO;
    rileggi_altro();
    if (!altro.trovata || altro.tbyb || !altro.hash) return ERR_NIENTE_PRIMA;
    car.annulla();
    ritorno_armato = true;
    ps250_log("aggiornamento: al prossimo spegnimento torno al firmware %u.%u dell'altro slot",
              altro.major, altro.minor);
    return ERR_NESSUNO;
}

uint8_t aggiornamento_bootsel_ora() {
#if !(defined(PS250_PROVA_BANCO) && PS250_PROVA_BANCO == 3)  // banco "accesa": BOOTSEL anche a BC250 "accesa"
    if (!macchina_spenta(pb_stato(), pb_sensore_alto())) return ERR_BC250_ACCESA;
#endif
    if (pb_pad_connessi() > 0) return ERR_PAD_CONNESSO;
    bootsel_subito = true;
    return ERR_NESSUNO;
}

void aggiornamento_imposta_flag(bool armato) {
    if (aggiornamento_flag_armato() == armato) return;
    Config_body c = get_config();
    c.ps250_aggiorna_al_collegamento = armato ? 1 : 0;
    config_imposta(c);
    salvataggio_segna_modifica();
    ps250_log("flag di aggiornamento al prossimo collegamento: %s", armato ? "ARMATO" : "disarmato");
}

bool aggiornamento_flag_armato() {
    return get_config().ps250_aggiorna_al_collegamento != 0;
}

bool aggiornamento_in_corso() {
    return car.in_corso();
}

bool aggiornamento_installazione_in_vista() {
    if (in_prova || car.stato() == CAR_INSTALLAZIONE) return true;
    return attesa_installazione(da_installare(), pb_stato(), pb_sensore_alto(), pb_pad_connessi(), pb_setup_bt());
}

uint8_t aggiornamento_stato() {
    return car.stato();
}

void aggiornamento_leggi(CaricamentoPs250 *out) {
    out->stato = car.stato();
    out->errore = car.stato() == CAR_ERRORE ? car.codice_errore() : ERR_NESSUNO;
    out->settori_scritti = car.settori_scritti();
    out->settori_totali = car.settori_totali();
    out->riservato = 0;
    out->dimensione = car.dimensione();
}

void aggiornamento_leggi_slot(SlotPs250 *out) {
    *out = SlotPs250{};
    out->modo = modo;
    out->slot_attivo = slot_attivo < 0 ? 0xFF : static_cast<uint8_t>(slot_attivo);
    out->esito = in_prova ? ESITO_IN_PROVA : esito;
    out->flag = (in_prova ? SLOT_FLAG_IN_PROVA : 0) | (altro.trovata ? SLOT_FLAG_ALTRO_VALIDO : 0) |
                (altro.trovata && altro.tbyb ? SLOT_FLAG_ALTRO_PROVA : 0) | (ritorno_armato ? SLOT_FLAG_RITORNO : 0);
    out->major = io.major;
    out->minor = io.minor;
    if (altro.trovata) {
        out->altro_major = altro.major;
        out->altro_minor = altro.minor;
    }
    out->capienza = aggiornamento_capacita();
    const uint32_t trascorsi = ora_ms() - t_avvio;
    out->ms_conferma = in_prova && trascorsi < T_CONFERMA_MAX_MS ? T_CONFERMA_MAX_MS - trascorsi : 0;
}

uint32_t aggiornamento_capacita() {
    return modo == SLOT_SCONOSCIUTO ? 0 : car.capacita();
}

bool aggiornamento_ab() {
    return modo == SLOT_AB;
}
