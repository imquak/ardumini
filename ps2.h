#ifndef PS2_H
#define PS2_H

#include <stdint.h>
#include <stdbool.h>

void ps2_init(void);
bool ps2_available(void);
bool ps2_try_getc(char *c);
char ps2_getc(void);

// Exposed for unit testing Set-2 scan code translation
void ps2_reset_decoder(void);
char ps2_process_scancode(uint8_t code);

#endif // PS2_H
