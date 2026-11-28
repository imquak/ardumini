#ifndef CONSOLE_H
#define CONSOLE_H

#include <stdbool.h>
#include <avr/pgmspace.h>

void console_init(void);
void console_putc(char c);
char console_getc(void);
bool console_try_getc(char *c);
bool console_available(void);
void console_puts(const char *str);
void console_puts_p(PGM_P str);

#endif // CONSOLE_H
