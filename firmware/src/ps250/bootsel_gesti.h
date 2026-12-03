//
// PS250 - tasto BOOTSEL del Pico, a firmware in funzione.
//
//   1 click  -> finestra di abbinamento di 30 s
//   3 click  -> modalita' aggiornamento (bootloader), SOLO a BC250 spenta
//
// Il tasto si legge ogni T_BOOTSEL_LETTURA_MS e solo senza controller connessi: ogni lettura
// sospende per pochi microsecondi l'accesso alla flash (core 1 parcheggiato).
//

#ifndef PS250_BOOTSEL_GESTI_H
#define PS250_BOOTSEL_GESTI_H

void bootsel_gesti_task();

#endif // PS250_BOOTSEL_GESTI_H
