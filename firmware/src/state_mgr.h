//
// Created by awalol on 2026/5/15.
//

#ifndef DS5_BRIDGE_STATE_MGR_H
#define DS5_BRIDGE_STATE_MGR_H

#include <cstdint>

#include "slots.h"

void state_init();
// Reset one slot's cached output state back to its connect-time defaults
// (player indicators on multi-slot builds). Called when a slot frees up so
// the next controller seated there doesn't inherit the previous pad's
// rumble/trigger/lightbar state.
void state_slot_reset(uint8_t slot);
// PS250: preamplificatore dell'altoparlante integrato (AudioControl2.SpeakerCompPreGain, 0-7),
// applicato a tutti gli slot e mantenuto alle riconnessioni. Non tocca state_get/state_update.
void state_imposta_preamp_altoparlante(uint8_t valore);
// Copy the cached 63-byte state for `slot` into `data` (which must be at
// least `size` bytes). Despite the historical name, this is a *getter* — host
// inputs go through state_update(), not here.
void state_get(uint8_t slot, uint8_t *data, uint8_t size);
// PS250: la riga dell'host (63 byte), anche con la modalita' solo audio attiva.
void state_get_host(uint8_t slot, uint8_t *data);
// PS250: modalita' solo audio. state_get() manda al pad di `slot` questa riga da 63 byte al posto
// dello stato dell'host (che resta aggiornato e torna con nullptr). Solo dal core 0.
void state_sostituisci_riga(uint8_t slot, const uint8_t *riga);
void state_update(uint8_t slot, const uint8_t *data, uint8_t size);

// Shared effective/ownership state for hybrid muting. Mute is an audio-path
// concern and audio serves the tier_audio_slot() controller only.
extern volatile bool g_firmware_mic_muted;
extern volatile bool g_host_hid_manages_mute;
extern volatile uint8_t g_last_uac_mute;

// Mute control helper functions (operate on the audio slot's state).
void state_set_local_mute(bool muted);
void state_toggle_local_mute();
void state_set_uac_mute(bool muted);
void state_reset_mute();
void state_push_to_bt();

#endif //DS5_BRIDGE_STATE_MGR_H
