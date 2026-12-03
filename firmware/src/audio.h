//
// Created by awalol on 2026/3/5.
//

#ifndef DS5_BRIDGE_AUDIO_H
#define DS5_BRIDGE_AUDIO_H

#include <cstdint>

void audio_init();
void audio_loop();
void core1_entry();
void set_headset(bool state);
void audio_set_mic_active(bool active);
// PS250: l'host ha aperto il microfono del DualSense (per lo stato nell'app).
bool audio_mic_attivo();
// PS250: modalita' solo audio, il DualSense non manda il microfono anche se l'host lo apre.
void audio_blocca_mic(bool bloccato);
void mic_add_queue(uint8_t *data);

#endif //DS5_BRIDGE_AUDIO_H
