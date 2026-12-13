#include "console.h"
#include "kernel.h"
#include "uart.h"
#include <avr/io.h>
#include <avr/interrupt.h>

static mutex_t console_mutex;
static volatile uint8_t console_lock_depth = 0;

void console_init(void) {
    mutex_init(&console_mutex);
    console_lock_depth = 0;
    uart_init();
}

void console_lock(void) {
    uint8_t sreg = SREG;
    cli();
    if (console_mutex.locked && console_mutex.owner == kernel_current_task_id()) {
        console_lock_depth++;
        SREG = sreg;
        return;
    }
    SREG = sreg;

    mutex_lock(&console_mutex);
    console_lock_depth = 1;
}

void console_unlock(void) {
    uint8_t sreg = SREG;
    cli();
    if (console_mutex.locked && console_mutex.owner == kernel_current_task_id()) {
        if (console_lock_depth > 1U) {
            console_lock_depth--;
            SREG = sreg;
            return;
        }
        console_lock_depth = 0;
    }
    SREG = sreg;

    mutex_unlock(&console_mutex);
}

void console_putc(char c) {
    uart_putc(c);
}

char console_getc(void) {
    return uart_getc();
}

bool console_try_getc(char *c) {
    return uart_try_getc(c);
}

bool console_available(void) {
    return uart_available();
}

uint16_t console_rx_dropped(void) {
    return uart_rx_dropped();
}

void console_puts(const char *str) {
    console_lock();
    uart_puts(str);
    console_unlock();
}

void console_puts_p(PGM_P str) {
    console_lock();
    uart_puts_p(str);
    console_unlock();
}

void console_put_u32(uint32_t value) {
    char buf[11];
    uint8_t i = 0;
    if (value == 0) {
        buf[i++] = '0';
    } else {
        while (value > 0 && i < sizeof(buf)) {
            buf[i++] = (char)('0' + (value % 10U));
            value /= 10U;
        }
    }

    console_lock();
    while (i > 0) {
        console_putc(buf[--i]);
    }
    console_unlock();
}

void console_clear(void) {
    console_lock();
    uart_puts_p(PSTR("\x1b[2J\x1b[H"));
    console_unlock();
}
