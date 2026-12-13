#ifndef HW_H
#define HW_H

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    HW_GPIO_IN = 0,
    HW_GPIO_PULLUP,
    HW_GPIO_OUT
} hw_gpio_mode_t;

bool hw_parse_pin(const char *str, uint8_t *pin_out);
bool hw_gpio_mode(uint8_t pin, hw_gpio_mode_t mode);
bool hw_gpio_write(uint8_t pin, uint8_t val);
int8_t hw_gpio_read(uint8_t pin);

uint16_t hw_adc_read(uint8_t channel);
bool hw_pwm_set(uint8_t pin, uint8_t duty);

#endif // HW_H
