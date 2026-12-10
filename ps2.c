#include "ps2.h"
#include "ring_buffer.h"
#include <stddef.h>

#ifdef UNIT_TEST_HOST
#define PROGMEM
#define pgm_read_byte(addr) (*(const uint8_t *)(addr))
#else
#include "timer.h"
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#endif

// PS/2 Set-2 unshifted scan code -> ASCII lookup (indices 0x00..0x7F)
static const uint8_t ps2_unshifted[128] PROGMEM = {
    [0x0D] = ' ',  // Tab -> single space
    [0x0E] = '`',
    [0x15] = 'q', [0x16] = '1', [0x1A] = 'z', [0x1B] = 's', [0x1C] = 'a',
    [0x1D] = 'w', [0x1E] = '2', [0x21] = 'c', [0x22] = 'x', [0x23] = 'd',
    [0x24] = 'e', [0x25] = '4', [0x26] = '3', [0x29] = ' ', [0x2A] = 'v',
    [0x2B] = 'f', [0x2C] = 't', [0x2D] = 'r', [0x2E] = '5', [0x31] = 'n',
    [0x32] = 'b', [0x33] = 'h', [0x34] = 'g', [0x35] = 'y', [0x36] = '6',
    [0x3A] = 'm', [0x3B] = 'j', [0x3C] = 'u', [0x3D] = '7', [0x3E] = '8',
    [0x41] = ',', [0x42] = 'k', [0x43] = 'i', [0x44] = 'o', [0x45] = '0',
    [0x46] = '9', [0x49] = '.', [0x4A] = '/', [0x4B] = 'l', [0x4C] = ';',
    [0x4D] = 'p', [0x4E] = '-', [0x52] = '\'', [0x54] = '[', [0x55] = '=',
    [0x5A] = '\r', [0x5B] = ']', [0x5D] = '\\', [0x66] = '\b',
    // Keypad digits/operators
    [0x69] = '1', [0x6B] = '4', [0x6C] = '7', [0x70] = '0', [0x71] = '.',
    [0x72] = '2', [0x73] = '5', [0x74] = '6', [0x75] = '8', [0x79] = '+',
    [0x7A] = '3', [0x7B] = '-', [0x7C] = '*', [0x7D] = '9'
};

static const uint8_t ps2_shifted[128] PROGMEM = {
    [0x0D] = ' ',
    [0x0E] = '~',
    [0x15] = 'Q', [0x16] = '!', [0x1A] = 'Z', [0x1B] = 'S', [0x1C] = 'A',
    [0x1D] = 'W', [0x1E] = '@', [0x21] = 'C', [0x22] = 'X', [0x23] = 'D',
    [0x24] = 'E', [0x25] = '$', [0x26] = '#', [0x29] = ' ', [0x2A] = 'V',
    [0x2B] = 'F', [0x2C] = 'T', [0x2D] = 'R', [0x2E] = '%', [0x31] = 'N',
    [0x32] = 'B', [0x33] = 'H', [0x34] = 'G', [0x35] = 'Y', [0x36] = '^',
    [0x3A] = 'M', [0x3B] = 'J', [0x3C] = 'U', [0x3D] = '&', [0x3E] = '*',
    [0x41] = '<', [0x42] = 'K', [0x43] = 'I', [0x44] = 'O', [0x45] = ')',
    [0x46] = '(', [0x49] = '>', [0x4A] = '?', [0x4B] = 'L', [0x4C] = ':',
    [0x4D] = 'P', [0x4E] = '_', [0x52] = '"', [0x54] = '{', [0x55] = '+',
    [0x5A] = '\r', [0x5B] = '}', [0x5D] = '|', [0x66] = '\b'
};

static ring_buffer_t ps2_rx_buffer;
static volatile bool is_break = false;
static volatile bool is_extended = false;
static volatile bool shift_down = false;
static volatile bool ctrl_down = false;

void ps2_reset_decoder(void) {
    ring_buffer_init(&ps2_rx_buffer);
    is_break = false;
    is_extended = false;
    shift_down = false;
    ctrl_down = false;
}

char ps2_process_scancode(uint8_t code) {
    if (code == 0xF0U) {
        is_break = true;
        return '\0';
    }
    if (code == 0xE0U) {
        is_extended = true;
        return '\0';
    }

    // Track modifier keys (Shift: 0x12 / 0x59, Ctrl: 0x14)
    if (code == 0x12U || code == 0x59U) {
        shift_down = !is_break;
        is_break = false;
        is_extended = false;
        return '\0';
    }
    if (code == 0x14U) {
        ctrl_down = !is_break;
        is_break = false;
        is_extended = false;
        return '\0';
    }

    if (is_break) {
        is_break = false;
        is_extended = false;
        return '\0';
    }

    if (is_extended) {
        is_extended = false;
        if (code == 0x5AU) { // Keypad Enter
            return '\r';
        }
        if (code == 0x4AU) { // Keypad /
            return '/';
        }
        return '\0';
    }

    if (code >= 128U) {
        return '\0';
    }

    uint8_t ch = shift_down
        ? pgm_read_byte(&ps2_shifted[code])
        : pgm_read_byte(&ps2_unshifted[code]);

    if (ctrl_down && ch == 'l') {
        return 0x0C; // Ctrl+L clear screen
    }
    return (char)ch;
}

#ifndef UNIT_TEST_HOST
// Hardware bit state for 11-bit PS/2 frame on INT0 (PD2=CLK, PD3=DATA)
static volatile uint8_t bit_count = 0;
static volatile uint8_t frame_byte = 0;
static volatile uint8_t parity_ones = 0;
static volatile uint32_t last_edge_tick = 0;

void ps2_init(void) {
    ps2_reset_decoder();
    bit_count = 0;
    frame_byte = 0;
    parity_ones = 0;
    last_edge_tick = 0;

    // Configure PD2 (INT0 / Clock) and PD3 (Data) as inputs with pull-ups
    DDRD &= (uint8_t)~((1 << PD2) | (1 << PD3));
    PORTD |= (1 << PD2) | (1 << PD3);

    // Trigger INT0 on falling edge of PS/2 Clock (ISC01 = 1, ISC00 = 0)
    EICRA = (uint8_t)((EICRA & ~(1 << ISC00)) | (1 << ISC01));
    EIFR = (1 << INTF0);
    EIMSK |= (1 << INT0);
}

bool ps2_available(void) {
    return !ring_buffer_is_empty(&ps2_rx_buffer);
}

bool ps2_try_getc(char *c) {
    uint8_t byte = 0;
    if (!ring_buffer_get(&ps2_rx_buffer, &byte)) {
        return false;
    }
    *c = (char)byte;
    return true;
}

char ps2_getc(void) {
    uint8_t byte = 0;
    while (!ring_buffer_get(&ps2_rx_buffer, &byte)) {
    }
    return (char)byte;
}

ISR(INT0_vect) {
    uint32_t now = g_system_ticks;
    if ((uint32_t)(now - last_edge_tick) > 15U) {
        bit_count = 0; // Recover frame sync after idle gap
    }
    last_edge_tick = now;

    uint8_t data_bit = (PIND & (1 << PD3)) ? 1U : 0U;

    if (bit_count == 0U) {
        // Start bit must be 0
        if (data_bit == 0U) {
            frame_byte = 0;
            parity_ones = 0;
            bit_count = 1U;
        }
    } else if (bit_count <= 8U) {
        frame_byte = (uint8_t)((frame_byte >> 1) | (data_bit << 7));
        parity_ones = (uint8_t)(parity_ones + data_bit);
        bit_count++;
    } else if (bit_count == 9U) {
        // Odd parity bit check
        if (((parity_ones + data_bit) & 1U) == 1U) {
            bit_count = 10U;
        } else {
            bit_count = 0U;
        }
    } else {
        // Stop bit must be 1
        if (data_bit == 1U) {
            char ascii = ps2_process_scancode(frame_byte);
            if (ascii != '\0') {
                ring_buffer_put(&ps2_rx_buffer, (uint8_t)ascii);
            }
        }
        bit_count = 0U;
    }
}
#endif // UNIT_TEST_HOST
