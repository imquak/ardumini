#include "console.h"
#include "kernel.h"
#include <avr/io.h>
#include <avr/interrupt.h>

#ifdef CONSOLE_STANDALONE
#include "ps2.h"
#include "ssd1306.h"
#else
#include "uart.h"
#endif

static mutex_t console_mutex;
static volatile uint8_t console_lock_depth = 0;

void console_init(void) {
    mutex_init(&console_mutex);
    console_lock_depth = 0;
#ifdef CONSOLE_STANDALONE
    ps2_init();
    ssd1306_init();
#else
    uart_init();
#endif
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
#ifdef CONSOLE_STANDALONE
    ssd1306_putc(c);
#else
    uart_putc(c);
#endif
}

char console_getc(void) {
#ifdef CONSOLE_STANDALONE
    return ps2_getc();
#else
    return uart_getc();
#endif
}

bool console_try_getc(char *c) {
#ifdef CONSOLE_STANDALONE
    return ps2_try_getc(c);
#else
    return uart_try_getc(c);
#endif
}

bool console_available(void) {
#ifdef CONSOLE_STANDALONE
    return ps2_available();
#else
    return uart_available();
#endif
}

void console_puts(const char *str) {
    console_lock();
#ifdef CONSOLE_STANDALONE
    while (*str) {
        ssd1306_putc(*str++);
    }
#else
    uart_puts(str);
#endif
    console_unlock();
}

void console_puts_p(PGM_P str) {
    console_lock();
#ifdef CONSOLE_STANDALONE
    char c;
    while ((c = (char)pgm_read_byte(str++)) != '\0') {
        ssd1306_putc(c);
    }
#else
    uart_puts_p(str);
#endif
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
#ifdef CONSOLE_STANDALONE
    ssd1306_clear();
#else
    uart_puts_p(PSTR("\x1b[2J\x1b[H"));
#endif
    console_unlock();
}
