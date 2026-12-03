//
// PS250 - servizio USB per l'app (AppImage, plugin Decky, CLI). Protocollo in protocollo.h.
//
// Le richieste arrivano su EP0 dentro tud_task() (core 0, ciclo principale): ogni comando fa
// solo copie di memoria e torna subito. Le azioni lente (abbinamento, dimentica, spegnimento dei
// controller, RSSI, misura dell'heap) sono messe in coda e le esegue servizio_usb_task().
//

#ifndef PS250_SERVIZIO_USB_H
#define PS250_SERVIZIO_USB_H

#include <cstdint>

#include "tusb.h"

// Da tud_vendor_control_xfer_cb() per bRequest == PS250_RICHIESTA, in tutte le fasi.
bool ps250_servizio_usb(uint8_t rhport, uint8_t fase, tusb_control_request_t const *richiesta);

// Nel ciclo principale.
void servizio_usb_task();

// Applica allo stato del pad l'amplificazione dell'altoparlante salvata (all'avvio).
void servizio_usb_applica_amplificazione();

#endif // PS250_SERVIZIO_USB_H
