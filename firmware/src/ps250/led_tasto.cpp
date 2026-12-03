//
// Anello LED del tasto in PWM. Attivo basso: livello PWM alto = LED spento.
//

#include "led_tasto.h"
#include "pb_config.h"

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"

static constexpr uint16_t PWM_TOP = 999;  // 1000 passi di luminosita'

static bool pwm_attivo = false;
static ModoLed modo_attuale = ModoLed::SPENTO;
static uint32_t t_inizio_modo = 0;
static uint32_t t_ultimo_aggiornamento = 0;
static uint16_t livello_attuale = 0;
static uint16_t livello_inizio_spegnimento = 0;
static bool live_raggiunto = false;

void led_tasto_init_precoce() {
    gpio_init(PIN_LED_TASTO);
    gpio_put(PIN_LED_TASTO, true); // alto = spento
    gpio_set_dir(PIN_LED_TASTO, GPIO_OUT);
}

static void imposta_permille(uint16_t permille) {
    if (permille > 1000) permille = 1000;
    livello_attuale = permille;
    // attivo basso: luminosita' massima = uscita sempre bassa
    pwm_set_gpio_level(PIN_LED_TASTO, static_cast<uint16_t>(PWM_TOP + 1 - permille));
}

void led_tasto_init() {
    const uint slice = pwm_gpio_to_slice_num(PIN_LED_TASTO);
    pwm_config cfg = pwm_get_default_config();
    // 1 kHz: clk_sys / (divisore * 1000). Divisore intero: niente float nel ciclo.
    pwm_config_set_clkdiv_int(&cfg, clock_get_hz(clk_sys) / (1000u * (PWM_TOP + 1u)));
    pwm_config_set_wrap(&cfg, PWM_TOP);
    pwm_init(slice, &cfg, false);
    pwm_set_gpio_level(PIN_LED_TASTO, PWM_TOP + 1); // spento
    pwm_set_enabled(slice, true);
    gpio_set_function(PIN_LED_TASTO, GPIO_FUNC_PWM);
    pwm_attivo = true;
}

void led_tasto_fisso(uint16_t permille) {
    if (pwm_attivo) imposta_permille(permille);
}

ModoLed led_tasto_task(uint32_t ora_ms, bool accesa, bool ricerca_forzata, uint32_t ms_da_accensione,
                       uint32_t ms_da_spegnimento, bool avviso, bool aggiornamento, bool installazione) {
    if (!pwm_attivo || ora_ms - t_ultimo_aggiornamento < T_LED_AGGIORNAMENTO_MS) return modo_attuale;
    t_ultimo_aggiornamento = ora_ms;

    ModoLed m = scegli_modo(accesa, ricerca_forzata, ms_da_accensione, ms_da_spegnimento, avviso, aggiornamento,
                            installazione);
    // Protezioni contro il giro dei contatori a 32 bit (circa 25-50 giorni senza cambi):
    // - la dissolvenza parte solo passando da acceso a spento, mai a macchina gia' spenta;
    // - raggiunto "live", non si torna a "booting" finche' la macchina non si spegne.
    if (m == ModoLed::SPEGNIMENTO && modo_attuale == ModoLed::SPENTO) m = ModoLed::SPENTO;
    if (!accesa) live_raggiunto = false;
    if (m == ModoLed::LIVE) live_raggiunto = true;
    if (m == ModoLed::BOOTING && live_raggiunto) m = ModoLed::LIVE;
    if (m != modo_attuale) {
        if (m == ModoLed::SPEGNIMENTO) {
            // la dissolvenza parte dalla luminosita' mostrata in questo istante
            livello_inizio_spegnimento = livello_attuale;
            t_inizio_modo = ora_ms - (ms_da_spegnimento < T_EFFETTO_SPEGNIMENTO_MS ? ms_da_spegnimento : 0);
        } else {
            t_inizio_modo = ora_ms;
        }
        modo_attuale = m;
    }
    imposta_permille(luminosita_permille(m, ora_ms - t_inizio_modo, livello_inizio_spegnimento));
    return m;
}
