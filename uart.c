#include "uart.h"
#include "ring_buffer.h"
#include "kernel.h"
#include <avr/io.h>
#include <avr/interrupt.h>

#ifndef F_CPU
#error "F_CPU must be defined before compiling uart.c"
#endif

#define UART_UBRR_VAL (((F_CPU + (4UL * UART_BAUD)) / (8UL * UART_BAUD)) - 1UL)

static ring_buffer_t rx_buffer;
static ring_buffer_t tx_buffer;
static sem_t rx_sem;
static sem_t tx_sem;
static volatile uint16_t rx_dropped_count = 0;

static void uart_putc_crlf(char c, char *prev) {
    if (c == '\n' && *prev != '\r') {
        uart_putc('\r');
    }
    uart_putc(c);
    *prev = c;
}

void uart_init(void) {
    UCSR0B = 0;

    ring_buffer_init(&rx_buffer);
    ring_buffer_init(&tx_buffer);
    sem_init(&rx_sem, 0, RING_BUFFER_SIZE - 1U);
    sem_init(&tx_sem, RING_BUFFER_SIZE - 1U, RING_BUFFER_SIZE - 1U);
    rx_dropped_count = 0;

    UBRR0 = (uint16_t)UART_UBRR_VAL;
    UCSR0A = (1 << U2X0);
    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);

    while (UCSR0A & (1 << RXC0)) {
        (void)UDR0;
    }

    UCSR0B = (1 << RXEN0) | (1 << TXEN0) | (1 << RXCIE0);
}

bool uart_available(void) {
    return !ring_buffer_is_empty(&rx_buffer);
}

uint16_t uart_rx_dropped(void) {
    uint8_t sreg = SREG;
    cli();
    uint16_t d = rx_dropped_count;
    SREG = sreg;
    return d;
}

bool uart_try_getc(char *c) {
    if (!sem_trywait(&rx_sem)) {
        return false;
    }
    uint8_t sreg = SREG;
    cli();
    uint8_t byte = 0;
    bool ok = ring_buffer_get(&rx_buffer, &byte);
    SREG = sreg;
    if (ok) {
        *c = (char)byte;
    }
    return ok;
}

void uart_putc(char c) {
    if (SREG & (1 << SREG_I)) {
        // Event-driven block when TX buffer is full (zero CPU busy-wait)
        sem_wait(&tx_sem);
    } else if (!sem_trywait(&tx_sem)) {
        // Interrupts disabled (pre-kernel or critical section): poll UDRE0 to free 1 slot
        while (ring_buffer_is_full(&tx_buffer)) {
            if (UCSR0A & (1 << UDRE0)) {
                uint8_t next = 0;
                if (ring_buffer_get(&tx_buffer, &next)) {
                    UDR0 = next;
                    break;
                }
            }
        }
    }

    uint8_t sreg = SREG;
    cli();
    ring_buffer_put(&tx_buffer, (uint8_t)c);
    UCSR0B |= (1 << UDRIE0);
    SREG = sreg;
}

char uart_getc(void) {
    sem_wait(&rx_sem);
    uint8_t sreg = SREG;
    cli();
    uint8_t byte = 0;
    ring_buffer_get(&rx_buffer, &byte);
    SREG = sreg;
    return (char)byte;
}

void uart_puts(const char *str) {
    char prev = 0;
    while (*str) {
        uart_putc_crlf(*str++, &prev);
    }
}

void uart_puts_p(PGM_P str) {
    char prev = 0;
    char c;
    while ((c = (char)pgm_read_byte(str++)) != '\0') {
        uart_putc_crlf(c, &prev);
    }
}

ISR(USART_RX_vect) {
    uint8_t c = UDR0;
    if (ring_buffer_put(&rx_buffer, c)) {
        sem_post(&rx_sem);
    } else {
        rx_dropped_count++;
    }
}

ISR(USART_UDRE_vect) {
    uint8_t c = 0;
    if (ring_buffer_get(&tx_buffer, &c)) {
        UDR0 = c;
        sem_post(&tx_sem);
    } else {
        UCSR0B &= ~(1 << UDRIE0);
    }
}
