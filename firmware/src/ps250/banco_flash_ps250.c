/*
 * PS250 - banchi flash di BTstack (abbinamenti) letti a indirizzo fisico.
 *
 * Copia di pico-sdk 2.2.0 src/rp2_common/pico_btstack/btstack_flash_bank.c con una sola
 * differenza: le letture passano dall'alias senza traduzione (flash_fisica.h), perche' dalla
 * 0.5.0 il firmware gira in una partizione e XIP_BASE non punta piu' all'inizio della flash.
 * Sostituisce quella dell'SDK con -Wl,--wrap=pico_flash_bank_instance (CMakeLists.txt): l'unica
 * chiamata e' in pico_cyw43_driver/btstack_cyw43.c, in un altro oggetto.
 *
 * Copyright (c) 2023 Raspberry Pi (Trading) Ltd.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "pico/btstack_flash_bank.h"
#include "pico/flash.h"
#include "hardware/sync.h"
#include "hardware/flash.h"
#include "hardware/regs/addressmap.h"
#include <string.h>

static_assert(PICO_FLASH_BANK_TOTAL_SIZE % (FLASH_SECTOR_SIZE * 2) == 0, "PICO_FLASH_BANK_TOTAL_SIZE invalid");
static_assert(PICO_FLASH_BANK_TOTAL_SIZE <= PICO_FLASH_SIZE_BYTES, "PICO_FLASH_BANK_TOTAL_SIZE too big");
static_assert(PICO_FLASH_BANK_STORAGE_OFFSET + PICO_FLASH_BANK_TOTAL_SIZE <= PICO_FLASH_SIZE_BYTES, "PICO_FLASH_BANK_TOTAL_SIZE too big");

#define PICO_FLASH_BANK_SIZE (PICO_FLASH_BANK_TOTAL_SIZE / 2)
#define FISICO(offset) ((const void *) (XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + (offset)))

static uint32_t banco_dimensione(void *context) {
    (void) context;
    return PICO_FLASH_BANK_SIZE;
}

static uint32_t banco_allineamento(void *context) {
    (void) context;
    return 1;
}

typedef struct {
    bool op_is_erase;
    uintptr_t p0;
    uintptr_t p1;
} mutation_operation_t;

static void banco_operazione(void *param) {
    const mutation_operation_t *mop = (const mutation_operation_t *) param;
    if (mop->op_is_erase) {
        flash_range_erase(mop->p0, PICO_FLASH_BANK_SIZE);
    } else {
        flash_range_program(mop->p0, (const uint8_t *) mop->p1, FLASH_PAGE_SIZE);
    }
}

static void banco_cancella(void *context, int bank) {
    (void) context;
    mutation_operation_t mop = {
        .op_is_erase = true,
        .p0 = PICO_FLASH_BANK_STORAGE_OFFSET + (PICO_FLASH_BANK_SIZE * bank),
    };
    flash_safe_execute(banco_operazione, &mop, UINT32_MAX);
}

static void banco_leggi(void *context, int bank, uint32_t offset, uint8_t *buffer, uint32_t size) {
    (void) context;
    if (bank > 1) return;
    if (offset >= PICO_FLASH_BANK_SIZE) return;
    if ((offset + size) > PICO_FLASH_BANK_SIZE) return;
    memcpy(buffer, FISICO(PICO_FLASH_BANK_STORAGE_OFFSET + (PICO_FLASH_BANK_SIZE * bank) + offset), size);
}

static void banco_scrivi(void *context, int bank, uint32_t offset, const uint8_t *data, uint32_t size) {
    (void) context;
    if (bank > 1) return;
    if (offset >= PICO_FLASH_BANK_SIZE) return;
    if ((offset + size) > PICO_FLASH_BANK_SIZE) return;
    if (size == 0) return;

    const uint32_t bank_start_pos = PICO_FLASH_BANK_STORAGE_OFFSET + (PICO_FLASH_BANK_SIZE * bank);
    const uint32_t first_page = offset / FLASH_PAGE_SIZE;
    const uint32_t last_page = (offset + size + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE;
    offset %= FLASH_PAGE_SIZE;
    uint32_t data_pos = 0;
    uint32_t size_left = size;

    for (uint32_t page = first_page; page < last_page; page++) {
        uint8_t page_data[FLASH_PAGE_SIZE];
        if (page == first_page && offset > 0) {
            memcpy(page_data, FISICO(bank_start_pos + (page * FLASH_PAGE_SIZE)), offset);
        }
        if (page == last_page - 1 && (offset + size_left) < FLASH_PAGE_SIZE) {
            memcpy(page_data + offset + size_left,
                   FISICO(bank_start_pos + (page * FLASH_PAGE_SIZE) + offset + size_left),
                   FLASH_PAGE_SIZE - offset - size_left);
        }
        const uint32_t size_to_copy = MIN(size_left, FLASH_PAGE_SIZE - offset);
        memcpy(page_data + offset, data + data_pos, size_to_copy);
        data_pos += size_to_copy;
        size_left -= size_to_copy;
        offset = 0;
        mutation_operation_t mop = {
            .op_is_erase = false,
            .p0 = bank_start_pos + (page * FLASH_PAGE_SIZE),
            .p1 = (uintptr_t) page_data,
        };
        flash_safe_execute(banco_operazione, &mop, UINT32_MAX);
    }
}

static const hal_flash_bank_t banco_ps250 = {
    &banco_dimensione,
    &banco_allineamento,
    &banco_cancella,
    &banco_leggi,
    &banco_scrivi,
};

const hal_flash_bank_t *__wrap_pico_flash_bank_instance(void) {
    return &banco_ps250;
}
