//
// Funzioni del dongle per PS250: implementazione su DS5-Linux-Bridge.
//

#include "pb_dongle.h"

#include "audio_solo.h"

#include "bt.h"
#include "hci.h"
#include "slots.h"
#include "wake.h"

uint8_t pb_slot_max() {
    return BT_MAX_SLOTS;
}

int pb_pad_connessi() {
    return bt_connected_count();
}

bool pb_pad_connesso(uint8_t slot) {
    BtStatus st{};
    bt_get_status(slot, &st);
    return st.connected;
}

bool pb_setup_bt() {
    return bt_setup_attivo();
}

bool pb_bt_pronto() {
    return hci_get_state() == HCI_STATE_WORKING;
}

void pb_avvia_abbinamento() {
    bt_start_pairing();
}

bool pb_finestra_abbinamento() {
    return bt_pairing_window_open();
}

void pb_disconnetti_tutti() {
    bt_disconnect_all();
}

void pb_spegni_pad(uint8_t slot) {
    bt_slot_power_off(slot);
}

void pb_trattieni_pad(bool attivo) {
    wake_sospendi_spegnimento_pad(attivo);
}

extern uint8_t interrupt_in_data[][63]; // main.cpp: ultimo report di ogni slot

void pb_leggi_tasti_pad(uint8_t slot, uint8_t &l2, uint8_t &r2, uint8_t &b8, uint8_t &b9) {
    // In modalita' solo audio l'host riceve un report neutro: le combinazioni leggono quello vero.
    if (audio_solo_input_neutro(slot)) {
        audio_solo_tasti_grezzi(l2, r2, b8, b9);
        return;
    }
    const uint8_t *r = interrupt_in_data[slot];
    l2 = r[4];
    r2 = r[5];
    b8 = r[8];
    b9 = r[9];
}
