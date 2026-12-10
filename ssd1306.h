#ifndef SSD1306_H
#define SSD1306_H

#include <stdint.h>

#define OLED_COLS 21U
#define OLED_ROWS 8U

void ssd1306_init(void);
void ssd1306_clear(void);
void ssd1306_putc(char c);
void ssd1306_flush(void);

#endif // SSD1306_H
