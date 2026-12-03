//
// PS250 - tasto BOOTSEL del Pico, a firmware in funzione (vedi bootsel_gesti.h).
//

#include "bootsel_gesti.h"

#include "aggiornamento.h"
#include "hardware/gpio.h" // GPIO_OVERRIDE_* per bootsel_button.h
#include "bootsel_button.h"
#include "conta_click.h"
#include "log_ps250.h"
#include "pb_config.h"
#include "pb_dongle.h"

#include "pico/time.h"

static ContaClick conta;
static uint32_t t_lettura = 0;

void bootsel_gesti_task() {
    const uint32_t ora = to_ms_since_boot(get_absolute_time());
    if (ora - t_lettura < T_BOOTSEL_LETTURA_MS) return;
    t_lettura = ora;
    if (pb_pad_connessi() > 0 || pb_setup_bt()) {
        conta.azzera();
        return;
    }
    const uint8_t click = conta.aggiorna(bootsel_button_pressed(), ora);
    if (click == 1) {
        ps250_log("BOOTSEL: abbinamento, finestra di 30 s (Create + PS sul controller)");
        pb_avvia_abbinamento();
    } else if (click == 3) {
        if (aggiornamento_bootsel_ora() == ERR_NESSUNO) {
            ps250_log("BOOTSEL premuto 3 volte: modalita' aggiornamento");
        } else {
            ps250_log("BOOTSEL premuto 3 volte: ignorato, la BC250 e' accesa (si spegnerebbe di colpo)");
        }
    } else if (click > 0) {
        ps250_log("BOOTSEL: %u click, nessuna azione", click);
    }
}
