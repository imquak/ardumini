#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/delay.h>
#include "console.h"

int main(void) {
    // Configure PB5 (Arduino Pin 13 onboard L LED) as output
    DDRB |= (1 << PB5);

    // Initialize USART0 and ring buffers via the Console Abstraction Layer
    console_init();

    // Enable global interrupts for USART_RX_vect and USART_UDRE_vect
    sei();

    // Startup banner stored strictly in Flash (PROGMEM) to preserve SRAM
    console_puts_p(PSTR("\x1b[2J\x1b[H")); // VT100 clear screen + home cursor
    console_puts_p(PSTR("========================================\n"));
    console_puts_p(PSTR("   ArduMini OS - Milestone 2 Booted\n"));
    console_puts_p(PSTR("   Interrupt-Driven Serial Console\n"));
    console_puts_p(PSTR("========================================\n"));
    console_puts_p(PSTR("Type or paste text in PuTTY (115200 8N1):\n\n"));

    uint16_t blink_counter = 0;
    char prev_rx = 0;

    while (1) {
        // Drain all buffered RX characters immediately so burst pastes never overflow
        char c;
        while (console_try_getc(&c)) {
            if (c == '\r') {
                console_puts_p(PSTR("\r\n"));
            } else if (c == '\n') {
                if (prev_rx != '\r') {
                    console_puts_p(PSTR("\r\n"));
                }
            } else if (c == '\b' || c == 0x7F) {
                console_puts_p(PSTR("\b \b"));
            } else {
                console_putc(c);
            }
            prev_rx = c;
        }

        // Toggle PB5 every 500 ms concurrently with non-blocking serial echo
        _delay_ms(1);
        blink_counter++;
        if (blink_counter >= 500U) {
            PINB = (1 << PB5);
            blink_counter = 0;
        }
    }
}
