#ifndef APP_H
#define APP_H

#include <stdbool.h>

typedef enum {
    LED_MODE_BLINK = 0,
    LED_MODE_ON,
    LED_MODE_OFF
} led_mode_t;

void app_led_set_mode(led_mode_t mode);
led_mode_t app_led_get_mode(void);

bool app_demo_start(void);
bool app_demo_stop(void);
bool app_demo_is_running(void);

bool app_vm_start(const char *filename);
bool app_vm_is_running(void);

#endif // APP_H
