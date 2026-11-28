#include "console.h"
#include "uart.h"

void console_init(void) {
    uart_init();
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

void console_puts(const char *str) {
    uart_puts(str);
}

void console_puts_p(PGM_P str) {
    uart_puts_p(str);
}
