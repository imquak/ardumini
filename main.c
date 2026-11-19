#include <avr/io.h>
#include <util/delay.h>

int main(void) {
    // PB5 is the LED pin on Arduino Uno (Pin 13)
    DDRB |= (1 << PB5);

    while (1) {
        PINB = (1 << PB5);   // Toggle PB5 (Pin 13 LED)
        _delay_ms(500);
    }
}