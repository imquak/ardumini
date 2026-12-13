#include "slab.h"
#include <stddef.h>
#include <string.h>

#ifdef UNIT_TEST_HOST
#define SLAB_ENTER_CRITICAL()
#define SLAB_EXIT_CRITICAL()
#else
#include <avr/io.h>
#include <avr/interrupt.h>
#define SLAB_ENTER_CRITICAL() uint8_t _sreg = SREG; cli()
#define SLAB_EXIT_CRITICAL()  SREG = _sreg
#endif

static uint8_t slab_pool[SLAB_BLOCK_COUNT * SLAB_BLOCK_SIZE];
static uint16_t slab_used_mask = 0;

void slab_init(void) {
    SLAB_ENTER_CRITICAL();
    slab_used_mask = 0;
    SLAB_EXIT_CRITICAL();
}

void *slab_alloc(void) {
    void *ptr = NULL;
    SLAB_ENTER_CRITICAL();
    for (uint8_t i = 0; i < SLAB_BLOCK_COUNT; i++) {
        uint16_t bit = (uint16_t)(1U << i);
        if ((slab_used_mask & bit) == 0U) {
            slab_used_mask |= bit;
            ptr = &slab_pool[(uint16_t)i * SLAB_BLOCK_SIZE];
            break;
        }
    }
    SLAB_EXIT_CRITICAL();
    if (ptr != NULL) {
        memset(ptr, 0, SLAB_BLOCK_SIZE);
    }
    return ptr;
}

bool slab_free(void *ptr) {
    if (ptr == NULL) {
        return false;
    }
    uintptr_t addr = (uintptr_t)ptr;
    uintptr_t base = (uintptr_t)slab_pool;
    uintptr_t end = base + sizeof(slab_pool);
    if (addr < base || addr >= end) {
        return false;
    }
    uintptr_t off = addr - base;
    if ((off % SLAB_BLOCK_SIZE) != 0U) {
        return false;
    }
    uint8_t idx = (uint8_t)(off / SLAB_BLOCK_SIZE);
    uint16_t bit = (uint16_t)(1U << idx);

    bool freed = false;
    SLAB_ENTER_CRITICAL();
    if ((slab_used_mask & bit) != 0U) {
        slab_used_mask &= (uint16_t)~bit;
        freed = true;
    }
    SLAB_EXIT_CRITICAL();
    return freed;
}

uint8_t slab_used_blocks(void) {
    SLAB_ENTER_CRITICAL();
    uint16_t m = slab_used_mask;
    SLAB_EXIT_CRITICAL();
    uint8_t count = 0;
    while (m != 0U) {
        count += (uint8_t)(m & 1U);
        m >>= 1;
    }
    return count;
}

uint8_t slab_free_blocks(void) {
    return (uint8_t)(SLAB_BLOCK_COUNT - slab_used_blocks());
}
