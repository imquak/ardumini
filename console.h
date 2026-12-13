#ifndef CONSOLE_H
#define CONSOLE_H

#include <stdint.h>
#include <stdbool.h>
#include <avr/pgmspace.h>

void console_init(void);
void console_lock(void);
void console_unlock(void);

void console_putc(char c);
char console_getc(void);
bool console_try_getc(char *c);
bool console_available(void);
uint16_t console_rx_dropped(void);

void console_puts(const char *str);
void console_puts_p(PGM_P str);
void console_put_u32(uint32_t value);
void console_clear(void);

#endif // CONSOLE_H
