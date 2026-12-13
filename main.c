#include "app.h"
#include "console.h"
#include "eeprom_fs.h"
#include "kernel.h"
#include "shell.h"
#include "slab.h"
#include "timer.h"
#include "vm.h"
#include <avr/io.h>
#include <avr/pgmspace.h>
#include <stddef.h>
#include <string.h>

#define LED_DDR  DDRB
#define LED_PORT PORTB
#define LED_PIN  PINB
#define LED_BIT  PB5

#define SHELL_STACK_SIZE 256U
#define BLINK_STACK_SIZE 96U
#define DEMO_STACK_SIZE  144U
#define VM_STACK_SIZE    208U

static uint8_t shell_stack[SHELL_STACK_SIZE];
static uint8_t blink_stack[BLINK_STACK_SIZE];
static uint8_t demo_stack[DEMO_STACK_SIZE];
static uint8_t vm_stack[VM_STACK_SIZE];

static volatile led_mode_t led_mode = LED_MODE_BLINK;
static volatile int8_t demo_task_id = -1;
static volatile int8_t vm_task_id = -1;
static char vm_bg_filename[EEPFS_NAME_LEN + 1U];

static void blink_task(void) {
    for (;;) {
        led_mode_t mode = led_mode;
        if (mode == LED_MODE_ON) {
            LED_PORT |= (1 << LED_BIT);
        } else if (mode == LED_MODE_OFF) {
            LED_PORT &= (uint8_t)~(1 << LED_BIT);
        } else {
            LED_PIN = (1 << LED_BIT);
        }
        task_sleep(500);
    }
}

static bool is_prime_u16(uint16_t n) {
    if (n < 2U) {
        return false;
    }
    for (uint16_t d = 2U; (uint32_t)d * d <= n; d++) {
        if ((n % d) == 0U) {
            return false;
        }
    }
    return true;
}

static void demo_task(void) {
    uint16_t candidate = 2U;
    uint32_t primes_found = 0;

    for (;;) {
        uint32_t burst_end = timer_get_ticks() + 150UL;
        while ((int32_t)(timer_get_ticks() - burst_end) < 0) {
            if (is_prime_u16(candidate)) {
                primes_found++;
            }
            candidate++;
            if (candidate > 5000U) {
                candidate = 2U;
            }
        }

        console_lock();
        console_puts_p(PSTR("\r\n[demo] tick="));
        console_put_u32(timer_get_ticks());
        console_puts_p(PSTR(" primes="));
        console_put_u32(primes_found);
        console_puts_p(PSTR("\r\n"));
        shell_redraw_prompt();
        console_unlock();

        task_sleep(1850);
    }
}

static void vm_bg_task(void) {
    vm_run_file(vm_bg_filename, false);
    console_lock();
    console_puts_p(PSTR("\r\n[vm] done\r\n"));
    shell_redraw_prompt();
    console_unlock();
    vm_task_id = -1;
}

void app_led_set_mode(led_mode_t mode) {
    led_mode = mode;
    if (mode == LED_MODE_ON) {
        LED_PORT |= (1 << LED_BIT);
    } else if (mode == LED_MODE_OFF) {
        LED_PORT &= (uint8_t)~(1 << LED_BIT);
    }
}

led_mode_t app_led_get_mode(void) {
    return led_mode;
}

bool app_demo_is_running(void) {
    if (demo_task_id <= 0) {
        return false;
    }
    const tcb_t *t = kernel_get_tcb((uint8_t)demo_task_id);
    return (t != NULL && t->state != TASK_UNUSED);
}

bool app_demo_start(void) {
    if (app_demo_is_running()) {
        return false;
    }
    demo_task_id = task_create("demo", demo_task, demo_stack, DEMO_STACK_SIZE, 1);
    return demo_task_id > 0;
}

bool app_demo_stop(void) {
    if (!app_demo_is_running()) {
        demo_task_id = -1;
        return false;
    }
    bool ok = task_kill((uint8_t)demo_task_id);
    demo_task_id = -1;
    return ok;
}

bool app_vm_is_running(void) {
    if (vm_task_id <= 0) {
        return false;
    }
    const tcb_t *t = kernel_get_tcb((uint8_t)vm_task_id);
    return (t != NULL && t->state != TASK_UNUSED);
}

bool app_vm_start(const char *filename) {
    if (app_vm_is_running() || filename == NULL) {
        return false;
    }
    if (!eepfs_find(filename, NULL, NULL)) {
        return false;
    }
    strncpy(vm_bg_filename, filename, EEPFS_NAME_LEN);
    vm_bg_filename[EEPFS_NAME_LEN] = '\0';
    vm_task_id = task_create("vm", vm_bg_task, vm_stack, VM_STACK_SIZE, 1);
    return vm_task_id > 0;
}

int main(void) {
    LED_DDR |= (1 << LED_BIT);

    slab_init();
    kernel_init();
    console_init();
    eepfs_init();

    task_create("shell", shell_task, shell_stack, SHELL_STACK_SIZE, 2);
    task_create("blink", blink_task, blink_stack, BLINK_STACK_SIZE, 1);

    kernel_start();
}
