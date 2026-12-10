#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>

extern volatile uint32_t g_system_ticks;

void timer1_init(void);
uint32_t timer_get_ticks(void);

#endif // TIMER_H
