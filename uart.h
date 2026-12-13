#ifndef UART_H
#define UART_H

#include <stdint.h>
#include <stdbool.h>
#include <avr/pgmspace.h>

#define UART_BAUD 115200UL

void uart_init(void);

bool uart_available(void);
bool uart_try_getc(char *c);
uint16_t uart_rx_dropped(void);

void uart_putc(char c);
char uart_getc(void);

void uart_puts(const char *str);
void uart_puts_p(PGM_P str);

#endif // UART_H
