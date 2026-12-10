#include "timer.h"
#include <avr/io.h>
#include <util/atomic.h>

#ifndef F_CPU
#error "F_CPU must be defined before compiling timer.c"
#endif

// 16 MHz / 64 prescaler = 250,000 Hz -> 250 ticks = exact 1.000 ms (OCR1A = 249)
#define TIMER1_OCR1A_VAL ((uint16_t)((F_CPU / (64UL * 1000UL)) - 1UL))

volatile uint32_t g_system_ticks = 0;

void timer1_init(void) {
    TCCR1A = 0;
    TCCR1B = 0;
    TCNT1 = 0;
    OCR1A = TIMER1_OCR1A_VAL;

    // CTC mode (WGM12 = 1), Prescaler = 64 (CS11 = 1, CS10 = 1)
    TCCR1B = (1 << WGM12) | (1 << CS11) | (1 << CS10);
    TIFR1 = (1 << OCF1A);   // Clear any stale compare flag
    TIMSK1 = (1 << OCIE1A); // Enable Timer1 Compare Match A interrupt
}

uint32_t timer_get_ticks(void) {
    uint32_t ticks;
    // Atomic 32-bit read on 8-bit AVR prevents torn reads across TIMER1_COMPA_vect
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        ticks = g_system_ticks;
    }
    return ticks;
}
