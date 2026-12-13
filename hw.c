#include "hw.h"
#include <avr/io.h>
#include <stddef.h>

static bool parse_u8_dec(const char *s, uint8_t *out) {
    if (s == NULL || *s == '\0') {
        return false;
    }
    uint16_t acc = 0;
    while (*s) {
        if (*s < '0' || *s > '9') {
            return false;
        }
        acc = (uint16_t)(acc * 10U + (uint8_t)(*s - '0'));
        if (acc > 255U) {
            return false;
        }
        s++;
    }
    *out = (uint8_t)acc;
    return true;
}

static bool pin_to_port(uint8_t pin, volatile uint8_t **ddr,
                        volatile uint8_t **port, volatile uint8_t **pin_reg,
                        uint8_t *bit) {
    if (pin >= 2U && pin <= 7U) {
        *ddr = &DDRD;
        *port = &PORTD;
        *pin_reg = &PIND;
        *bit = pin;
        return true;
    }
    if (pin >= 8U && pin <= 13U) {
        *ddr = &DDRB;
        *port = &PORTB;
        *pin_reg = &PINB;
        *bit = (uint8_t)(pin - 8U);
        return true;
    }
    if (pin >= 14U && pin <= 19U) {
        *ddr = &DDRC;
        *port = &PORTC;
        *pin_reg = &PINC;
        *bit = (uint8_t)(pin - 14U);
        return true;
    }
    return false;
}

bool hw_parse_pin(const char *str, uint8_t *pin_out) {
    if (str == NULL || *str == '\0' || pin_out == NULL) {
        return false;
    }
    uint8_t val = 0;
    if (str[0] == 'A' || str[0] == 'a') {
        if (!parse_u8_dec(&str[1], &val) || val > 5U) {
            return false;
        }
        *pin_out = (uint8_t)(14U + val);
        return true;
    }
    if (str[0] == 'D' || str[0] == 'd') {
        if (!parse_u8_dec(&str[1], &val)) {
            return false;
        }
    } else if (!parse_u8_dec(str, &val)) {
        return false;
    }

    // Protect D0 (RX) and D1 (TX) from accidentally breaking serial console
    if (val < 2U || val > 19U) {
        return false;
    }
    *pin_out = val;
    return true;
}

bool hw_gpio_mode(uint8_t pin, hw_gpio_mode_t mode) {
    volatile uint8_t *ddr, *port, *pin_reg;
    uint8_t bit = 0;
    if (!pin_to_port(pin, &ddr, &port, &pin_reg, &bit)) {
        return false;
    }
    uint8_t mask = (uint8_t)(1U << bit);
    if (mode == HW_GPIO_OUT) {
        *ddr |= mask;
    } else if (mode == HW_GPIO_PULLUP) {
        *ddr &= (uint8_t)~mask;
        *port |= mask;
    } else {
        *ddr &= (uint8_t)~mask;
        *port &= (uint8_t)~mask;
    }
    return true;
}

bool hw_gpio_write(uint8_t pin, uint8_t val) {
    volatile uint8_t *ddr, *port, *pin_reg;
    uint8_t bit = 0;
    if (!pin_to_port(pin, &ddr, &port, &pin_reg, &bit)) {
        return false;
    }
    uint8_t mask = (uint8_t)(1U << bit);
    *ddr |= mask;
    if (val) {
        *port |= mask;
    } else {
        *port &= (uint8_t)~mask;
    }
    return true;
}

int8_t hw_gpio_read(uint8_t pin) {
    volatile uint8_t *ddr, *port, *pin_reg;
    uint8_t bit = 0;
    if (!pin_to_port(pin, &ddr, &port, &pin_reg, &bit)) {
        return -1;
    }
    return ((*pin_reg & (1U << bit)) != 0U) ? 1 : 0;
}

uint16_t hw_adc_read(uint8_t channel) {
    if (channel > 5U) {
        return 0;
    }
    // AVCC (5V) reference, right-adjusted 10-bit result
    ADMUX = (uint8_t)((1 << REFS0) | (channel & 0x07U));
    // Enable ADC, prescaler = 128 -> 125 kHz ADC clock at 16 MHz
    ADCSRA = (1 << ADEN) | (1 << ADPS2) | (1 << ADPS1) | (1 << ADPS0);
    ADCSRA |= (1 << ADSC);
    while (ADCSRA & (1 << ADSC)) {
    }
    return ADC;
}

bool hw_pwm_set(uint8_t pin, uint8_t duty) {
    // Hardware PWM on Timer0 (D5/D6) and Timer2 (D3/D11); Timer1 stays reserved for 1 ms OS tick
    switch (pin) {
        case 3: // PD3 = OC2B
            DDRD |= (1 << PD3);
            TCCR2A = (uint8_t)((TCCR2A & ~(1 << COM2B0)) | (1 << WGM21) | (1 << WGM20));
            TCCR2B = (1 << CS22); // Prescaler 64 (~976 Hz)
            if (duty == 0U) {
                TCCR2A &= (uint8_t)~(1 << COM2B1);
                PORTD &= (uint8_t)~(1 << PD3);
            } else {
                TCCR2A |= (1 << COM2B1);
                OCR2B = duty;
            }
            return true;

        case 5: // PD5 = OC0B
            DDRD |= (1 << PD5);
            TCCR0A = (uint8_t)((TCCR0A & ~(1 << COM0B0)) | (1 << WGM01) | (1 << WGM00));
            TCCR0B = (1 << CS01) | (1 << CS00); // Prescaler 64 (~976 Hz)
            if (duty == 0U) {
                TCCR0A &= (uint8_t)~(1 << COM0B1);
                PORTD &= (uint8_t)~(1 << PD5);
            } else {
                TCCR0A |= (1 << COM0B1);
                OCR0B = duty;
            }
            return true;

        case 6: // PD6 = OC0A
            DDRD |= (1 << PD6);
            TCCR0A = (uint8_t)((TCCR0A & ~(1 << COM0A0)) | (1 << WGM01) | (1 << WGM00));
            TCCR0B = (1 << CS01) | (1 << CS00);
            if (duty == 0U) {
                TCCR0A &= (uint8_t)~(1 << COM0A1);
                PORTD &= (uint8_t)~(1 << PD6);
            } else {
                TCCR0A |= (1 << COM0A1);
                OCR0A = duty;
            }
            return true;

        case 11: // PB3 = OC2A
            DDRB |= (1 << PB3);
            TCCR2A = (uint8_t)((TCCR2A & ~(1 << COM2A0)) | (1 << WGM21) | (1 << WGM20));
            TCCR2B = (1 << CS22);
            if (duty == 0U) {
                TCCR2A &= (uint8_t)~(1 << COM2A1);
                PORTB &= (uint8_t)~(1 << PB3);
            } else {
                TCCR2A |= (1 << COM2A1);
                OCR2A = duty;
            }
            return true;

        default:
            return false;
    }
}
