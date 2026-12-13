#ifndef SLAB_H
#define SLAB_H

#include <stdint.h>
#include <stdbool.h>

#define SLAB_BLOCK_SIZE  16U
#define SLAB_BLOCK_COUNT 16U // 256 bytes total static pool, tracked by 16-bit bitmask

void slab_init(void);
void *slab_alloc(void);
bool slab_free(void *ptr);

uint8_t slab_used_blocks(void);
uint8_t slab_free_blocks(void);

#endif // SLAB_H
