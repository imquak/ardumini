#include "uart.h"
#include "ring_buffer.h"
#include <avr/io.h>
#include <avr/interrupt.h>

#ifndef F_CPU
#error "F_CPU must be defined before compiling uart.c"
#endif

// Rounded UBRR0 value for double-speed mode (U2X0 = 1):
// At 16 MHz and 115200 baud: ((16000000 + 4 * 115200) / (8 * 115200)) - 1 = 16 (+2.12% error)
#define UART_UBRR_VAL (((F_CPU + (4UL * UART_BAUD)) / (8UL * UART_BAUD)) - 1UL)

static ring_buffer_t rx_buffer;
static ring_buffer_t tx_buffer;

static void uart_putc_crlf(char c, char *prev) {
    if (c == '\n' && *prev != '\r') {
        uart_putc('\r');
    }
    uart_putc(c);
    *prev = c;
}

void uart_init(void) {
    // Disable USART0 and its interrupts before reconfiguring (clears any bootloader state)
    UCSR0B = 0;

    ring_buffer_init(&rx_buffer);
    ring_buffer_init(&tx_buffer);

    // 115200 baud at 16 MHz using double-speed asynchronous mode (U2X0 = 1)
    UBRR0 = (uint16_t)UART_UBRR_VAL;
    UCSR0A = (1 << U2X0);

    // 8 data bits, no parity, 1 stop bit (8N1)
    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);

    // Drain any stale bytes left in the 2-byte hardware RX FIFO
    while (UCSR0A & (1 << RXC0)) {
        (void)UDR0;
    }

    // Enable receiver, transmitter, and RX complete interrupt;
    // UDRIE0 stays disabled until tx_buffer holds outgoing bytes
    UCSR0B = (1 << RXEN0) | (1 << TXEN0) | (1 << RXCIE0);
}

bool uart_available(void) {
    return !ring_buffer_is_empty(&rx_buffer);
}

bool uart_try_getc(char *c) {
    uint8_t byte = 0;
    if (!ring_buffer_get(&rx_buffer, &byte)) {
        return false;
    }
    *c = (char)byte;
    return true;
}

void uart_putc(char c) {
    // Wait for space in tx_buffer; if interrupts are disabled, poll UDRE0 to avoid deadlock
    while (ring_buffer_is_full(&tx_buffer)) {
        if (!(SREG & (1 << SREG_I))) {
            if (UCSR0A & (1 << UDRE0)) {
                uint8_t next = 0;
                if (ring_buffer_get(&tx_buffer, &next)) {
                    UDR0 = next;
                }
            }
        }
    }

    // Guard tx_buffer head and UCSR0B read-modify-write against USART_UDRE_vect
    uint8_t sreg = SREG;
    cli();
    ring_buffer_put(&tx_buffer, (uint8_t)c);
    UCSR0B |= (1 << UDRIE0);
    SREG = sreg;
}

char uart_getc(void) {
    uint8_t c = 0;
    while (!ring_buffer_get(&rx_buffer, &c)) {
        // Wait until ISR(USART_RX_vect) enqueues a byte
    }
    return (char)c;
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

// Fired by hardware when a complete byte arrives in UDR0
ISR(USART_RX_vect) {
    uint8_t c = UDR0;
    ring_buffer_put(&rx_buffer, c);
}

// Fired by hardware when UDR0 is ready for the next outgoing byte
ISR(USART_UDRE_vect) {
    uint8_t c = 0;
    if (ring_buffer_get(&tx_buffer, &c)) {
        UDR0 = c;
    } else {
        // Buffer empty: disable UDRIE0 so this ISR stops firing
        UCSR0B &= ~(1 << UDRIE0);
    }
}
