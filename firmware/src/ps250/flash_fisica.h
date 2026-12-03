//
// PS250 - letture della flash a indirizzo FISICO.
//
// Dalla 0.5.0 il firmware gira in una partizione (slot A o B, vedi aggiornamento.cpp): il bootrom
// trasla XIP_BASE sull'inizio della partizione, quindi XIP_BASE + offset non e' piu' l'offset
// fisico. Configurazione, abbinamenti BTstack e l'altra partizione si leggono dall'alias senza
// traduzione (e senza cache: dopo una scrittura non serve svuotare niente). Le scritture
// (flash_range_erase/program) usano gia' offset fisici e non cambiano.
//

#ifndef PS250_FLASH_FISICA_H
#define PS250_FLASH_FISICA_H

#include "hardware/regs/addressmap.h"

#define PS250_FLASH_FISICA(offset) ((const void *) (XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + (offset)))

#endif // PS250_FLASH_FISICA_H
