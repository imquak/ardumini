#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdint.h>
#include <stdbool.h>

#define RING_BUFFER_SIZE 64U
#define RING_BUFFER_MASK (RING_BUFFER_SIZE - 1U)

_Static_assert((RING_BUFFER_SIZE >= 2U) && (RING_BUFFER_SIZE <= 256U),
               "RING_BUFFER_SIZE must fit within uint8_t index range");
_Static_assert((RING_BUFFER_SIZE & (RING_BUFFER_SIZE - 1U)) == 0U,
               "RING_BUFFER_SIZE must be a power of two");

typedef struct {
    volatile uint8_t buffer[RING_BUFFER_SIZE];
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
    return ((uint8_t)(rb->head + 1U) & RING_BUFFER_MASK) == rb->tail;
}

static inline bool ring_buffer_put(ring_buffer_t *rb, uint8_t data) {
    uint8_t head = rb->head;
    uint8_t next = (uint8_t)(head + 1U) & RING_BUFFER_MASK;
    if (next == rb->tail) {
        return false; // Buffer full: drop byte rather than overwriting unread data
    }
    rb->buffer[head] = data;
    rb->head = next;
    return true;
}

static inline bool ring_buffer_get(ring_buffer_t *rb, uint8_t *data) {
    uint8_t tail = rb->tail;
    if (rb->head == tail) {
        return false; // Buffer empty
    }
    *data = rb->buffer[tail];
    rb->tail = (uint8_t)(tail + 1U) & RING_BUFFER_MASK;
    return true;
}

#endif // RING_BUFFER_H
