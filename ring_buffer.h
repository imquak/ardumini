#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdint.h>
#include <stdbool.h>

#define RING_BUFFER_SIZE 64 // Must be a power of two
#define RING_BUFFER_MASK (RING_BUFFER_SIZE - 1) // & RING_BUFFER_MASK is basically modulo RING_BUFFER_SIZE, but faster

typedef struct {
    uint8_t buffer[RING_BUFFER_SIZE];
    volatile uint8_t head;
    volatile uint8_t tail;
} ring_buffer_t;

static inline void ring_buffer_init(ring_buffer_t *rb) {
    rb->head = 0;
    rb->tail = 0;
}

static inline bool ring_buffer_is_empty(const ring_buffer_t *rb) {
    return rb->head == rb->tail;
}

static inline bool ring_buffer_is_full(const ring_buffer_t *rb) {
    return ((rb->head + 1) & RING_BUFFER_MASK) == rb->tail;
}

static inline bool ring_buffer_put(ring_buffer_t *rb, uint8_t data) {
    uint8_t next = (rb->head + 1) & RING_BUFFER_MASK;
    if (next == rb->tail) {
        return false; // Buffer full
    }
    rb->buffer[rb->head] = data;
    rb->head = next;
    return true;
}

static inline bool ring_buffer_get(ring_buffer_t *rb, uint8_t *data) {
    if (rb->head == rb->tail) {
        return false; // Buffer empty
    }
    *data = rb->buffer[rb->tail];
    rb->tail = (rb->tail + 1) & RING_BUFFER_MASK;
    return true;
}

#endif
