#ifndef KERNEL_H
#define KERNEL_H

#include <stdint.h>
#include <stdbool.h>

#define MAX_TASKS     5U
#define TASK_NAME_LEN 8U
#define STACK_CANARY  0xAAU

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED
} task_state_t;

typedef struct mutex {
    volatile bool locked;
    volatile uint8_t owner;
    struct mutex *next;
} mutex_t;

typedef struct {
    volatile uint8_t count;
    uint8_t max_count;
} sem_t;

typedef struct {
    uint8_t *sp;
    uint8_t *stack_base;
    uint16_t stack_size;
    uint32_t wake_tick;
    uint32_t cpu_ticks;
    const void *wait_obj; // Points to mutex_t or sem_t when TASK_BLOCKED on IPC; NULL for sleep
    task_state_t state;
    uint8_t priority;
    uint8_t id;
    char name[TASK_NAME_LEN];
} tcb_t;

void kernel_init(void);
int8_t task_create(const char *name, void (*entry)(void),
                   uint8_t *stack, uint16_t stack_size, uint8_t priority);
bool task_kill(uint8_t id);
void yield(void);
void task_sleep(uint32_t ms);
void kernel_start(void) __attribute__((noreturn));
void kernel_reboot(void) __attribute__((noreturn));

// Synchronization primitives
void mutex_init(mutex_t *m);
void mutex_lock(mutex_t *m);
void mutex_unlock(mutex_t *m);

void sem_init(sem_t *s, uint8_t initial_count, uint8_t max_count);
bool sem_trywait(sem_t *s);
void sem_wait(sem_t *s);
void sem_post(sem_t *s);

// Kernel telemetry & introspection
const tcb_t *kernel_get_tcb(uint8_t id);
uint8_t kernel_current_task_id(void);
uint16_t kernel_task_stack_used(uint8_t id);
void kernel_get_static_mem(uint16_t *data_bytes, uint16_t *bss_bytes, uint16_t *total_sram);

#endif // KERNEL_H
