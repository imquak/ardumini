#ifndef UART_H
#define UART_H

#include <stdint.h>
#include <stdbool.h>
#include <avr/pgmspace.h>

#define UART_BAUD 115200UL

void uart_init(void);

// Non-blocking checks and read
bool uart_available(void);
bool uart_try_getc(char *c);

// Blocking byte I/O (driven by TX/RX ring buffers)
void uart_putc(char c);
char uart_getc(void);

// String & Flash-string helpers (normalizes '\n' -> "\r\n")
void uart_puts(const char *str);
void uart_puts_p(PGM_P str);

#endif // UART_H
