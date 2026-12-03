//
// PS250 - punto d'ingresso del codice PS250 dentro DS5-Linux-Bridge.
//

#include "ps250.h"

#include "aggiornamento.h"
#include "audio_solo.h"
#include "bootsel_gesti.h"
#include "log_ps250.h"
#include "power_bridge.h"
#include "salvataggio.h"
#include "servizio_usb.h"
#include "uart_asincrona.h"

#ifndef PICO_PROGRAM_VERSION_STRING
#define PICO_PROGRAM_VERSION_STRING "sconosciuta"
#endif

void ps250_init_precoce() {
    pb_init_precoce();
}

void ps250_init() {
    uart_asincrona_init(); // da qui in poi i log non fermano piu' il ciclo principale
    ps250_log("PS250 %s (base DS5-Linux-Bridge v2.3.0-beta.1, WiFi spento)", PICO_PROGRAM_VERSION_STRING);
    pb_init();
    aggiornamento_init();
    servizio_usb_applica_amplificazione();
}

void ps250_task() {
    pb_task(aggiornamento_in_corso(), aggiornamento_installazione_in_vista());
    servizio_usb_task();
    audio_solo_task();
    salvataggio_task();
    aggiornamento_task();
    bootsel_gesti_task();
    uart_asincrona_svuota();
}
