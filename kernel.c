#include "kernel.h"
#include "timer.h"
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#include <avr/sleep.h>
#include <avr/wdt.h>
#include <stddef.h>

#define IDLE_STACK_SIZE 80U

extern uint8_t __data_start;
extern uint8_t __data_end;
extern uint8_t __bss_start;
extern uint8_t __bss_end;

// Clear MCUSR and disable Watchdog Timer early on reset to prevent WDT reboot loops
void kernel_wdt_early_init(void) __attribute__((naked, used, section(".init3")));
void kernel_wdt_early_init(void) {
    MCUSR = 0;
    wdt_disable();
}

// Accessed directly from naked inline assembly context switchers
volatile uint8_t * volatile g_current_sp __attribute__((used)) = NULL;

static tcb_t tasks[MAX_TASKS];
static uint8_t current_task = 0;
static uint8_t idle_stack[IDLE_STACK_SIZE];
static mutex_t *mutex_list = NULL;

static void emergency_uart_putc(char c) {
    if (c == '\n') {
        while (!(UCSR0A & (1 << UDRE0))) {}
        UDR0 = '\r';
    }
    while (!(UCSR0A & (1 << UDRE0))) {}
    UDR0 = (uint8_t)c;
}

static void emergency_uart_puts(const char *s) {
    while (*s) {
        emergency_uart_putc(*s++);
    }
}

static void emergency_uart_puts_p(PGM_P s) {
    char c;
    while ((c = (char)pgm_read_byte(s++)) != '\0') {
        emergency_uart_putc(c);
    }
}

static void kernel_stack_panic(const tcb_t *t) __attribute__((noreturn));
static void kernel_stack_panic(const tcb_t *t) {
    cli();
    emergency_uart_puts_p(PSTR("\n[PANIC] Stack overflow in task: "));
    emergency_uart_puts(t->name);
    emergency_uart_puts_p(PSTR("\nRebooting via WDT...\n"));
    for (volatile uint16_t d = 0; d < 20000U; d++) {}
    kernel_reboot();
}

#define SAVE_CONTEXT()                                      \
    __asm__ __volatile__(                                   \
        "push r0                    \n\t"                   \
        "in   r0, __SREG__          \n\t"                   \
        "cli                        \n\t"                   \
        "push r0                    \n\t"                   \
        "push r1                    \n\t"                   \
        "clr  r1                    \n\t"                   \
        "push r2                    \n\t"                   \
        "push r3                    \n\t"                   \
        "push r4                    \n\t"                   \
        "push r5                    \n\t"                   \
        "push r6                    \n\t"                   \
        "push r7                    \n\t"                   \
        "push r8                    \n\t"                   \
        "push r9                    \n\t"                   \
        "push r10                   \n\t"                   \
        "push r11                   \n\t"                   \
        "push r12                   \n\t"                   \
        "push r13                   \n\t"                   \
        "push r14                   \n\t"                   \
        "push r15                   \n\t"                   \
        "push r16                   \n\t"                   \
        "push r17                   \n\t"                   \
        "push r18                   \n\t"                   \
        "push r19                   \n\t"                   \
        "push r20                   \n\t"                   \
        "push r21                   \n\t"                   \
        "push r22                   \n\t"                   \
        "push r23                   \n\t"                   \
        "push r24                   \n\t"                   \
        "push r25                   \n\t"                   \
        "push r26                   \n\t"                   \
        "push r27                   \n\t"                   \
        "push r28                   \n\t"                   \
        "push r29                   \n\t"                   \
        "push r30                   \n\t"                   \
        "push r31                   \n\t"                   \
        "in   r26, __SP_L__         \n\t"                   \
        "sts  g_current_sp, r26     \n\t"                   \
        "in   r27, __SP_H__         \n\t"                   \
        "sts  g_current_sp + 1, r27 \n\t"                   \
    )

#define RESTORE_CONTEXT_AND_RETI()                          \
    __asm__ __volatile__(                                   \
        "lds  r26, g_current_sp     \n\t"                   \
        "out  __SP_L__, r26         \n\t"                   \
        "lds  r27, g_current_sp + 1 \n\t"                   \
        "out  __SP_H__, r27         \n\t"                   \
        "pop  r31                   \n\t"                   \
        "pop  r30                   \n\t"                   \
        "pop  r29                   \n\t"                   \
        "pop  r28                   \n\t"                   \
        "pop  r27                   \n\t"                   \
        "pop  r26                   \n\t"                   \
        "pop  r25                   \n\t"                   \
        "pop  r24                   \n\t"                   \
        "pop  r23                   \n\t"                   \
        "pop  r22                   \n\t"                   \
        "pop  r21                   \n\t"                   \
        "pop  r20                   \n\t"                   \
        "pop  r19                   \n\t"                   \
        "pop  r18                   \n\t"                   \
        "pop  r17                   \n\t"                   \
        "pop  r16                   \n\t"                   \
        "pop  r15                   \n\t"                   \
        "pop  r14                   \n\t"                   \
        "pop  r13                   \n\t"                   \
        "pop  r12                   \n\t"                   \
        "pop  r11                   \n\t"                   \
        "pop  r10                   \n\t"                   \
        "pop  r9                    \n\t"                   \
        "pop  r8                    \n\t"                   \
        "pop  r7                    \n\t"                   \
        "pop  r6                    \n\t"                   \
        "pop  r5                    \n\t"                   \
        "pop  r4                    \n\t"                   \
        "pop  r3                    \n\t"                   \
        "pop  r2                    \n\t"                   \
        "pop  r1                    \n\t"                   \
        "pop  r0                    \n\t"                   \
        "clt                        \n\t"                   \
        "bld  r0, 7                 \n\t"                   \
        "out  __SREG__, r0          \n\t"                   \
        "pop  r0                    \n\t"                   \
        "reti                       \n\t"                   \
    )

static void idle_task(void) {
    set_sleep_mode(SLEEP_MODE_IDLE);
    for (;;) {
        sleep_mode();
    }
}

static void task_exit_trampoline(void) {
    task_kill(current_task);
    for (;;) {
        yield();
    }
}

void kernel_schedule(uint8_t is_tick) __attribute__((used, noinline));
void kernel_schedule(uint8_t is_tick) {
    tcb_t *cur = &tasks[current_task];
    if (cur->state != TASK_UNUSED) {
        // Active runtime stack-canary check on bottom guard bytes
        if (cur->stack_base[0] != STACK_CANARY || cur->stack_base[1] != STACK_CANARY) {
            kernel_stack_panic(cur);
        }
        cur->sp = (uint8_t *)g_current_sp;
        if (cur->state == TASK_RUNNING) {
            cur->state = TASK_READY;
        }
    }

    if (is_tick) {
        uint32_t now = ++g_system_ticks;
        if (cur->state != TASK_UNUSED) {
            cur->cpu_ticks++;
        }

        // Wake expired sleep tasks (wait_obj == NULL)
        for (uint8_t i = 0; i < MAX_TASKS; i++) {
            if (tasks[i].state == TASK_BLOCKED && tasks[i].wait_obj == NULL) {
                if ((int32_t)(now - tasks[i].wake_tick) >= 0) {
                    tasks[i].state = TASK_READY;
                }
            }
        }
    }

    // Priority + round-robin selection
    uint8_t best_idx = 0;
    uint8_t best_prio = 0;
    for (uint8_t offset = 1; offset <= MAX_TASKS; offset++) {
        uint8_t idx = (uint8_t)((current_task + offset) % MAX_TASKS);
        if (tasks[idx].state == TASK_READY && tasks[idx].priority >= best_prio) {
            if (tasks[idx].priority > best_prio || (best_idx == 0 && idx != 0)) {
                best_prio = tasks[idx].priority;
                best_idx = idx;
            }
        }
    }

    current_task = best_idx;
    tasks[current_task].state = TASK_RUNNING;
    g_current_sp = tasks[current_task].sp;
}

void kernel_init(void) {
    for (uint8_t i = 0; i < MAX_TASKS; i++) {
        tasks[i].state = TASK_UNUSED;
        tasks[i].sp = NULL;
        tasks[i].stack_base = NULL;
        tasks[i].stack_size = 0;
        tasks[i].id = i;
        tasks[i].name[0] = '\0';
    }
    current_task = 0;
    g_current_sp = NULL;
    mutex_list = NULL;

    task_create("idle", idle_task, idle_stack, IDLE_STACK_SIZE, 0);
}

int8_t task_create(const char *name, void (*entry)(void),
                   uint8_t *stack, uint16_t stack_size, uint8_t priority) {
    if (entry == NULL || stack == NULL || stack_size < 48U) {
        return -1;
    }

    uint8_t sreg = SREG;
    cli();

    int8_t slot = -1;
    for (uint8_t i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            slot = (int8_t)i;
            break;
        }
    }
    if (slot < 0) {
        SREG = sreg;
        return -1;
    }

    for (uint16_t i = 0; i < stack_size; i++) {
        stack[i] = STACK_CANARY;
    }

    uint8_t *sp = &stack[stack_size - 1U];

    uint16_t exit_addr = (uint16_t)task_exit_trampoline;
    *sp-- = (uint8_t)(exit_addr & 0xFFU);
    *sp-- = (uint8_t)((exit_addr >> 8) & 0xFFU);

    uint16_t entry_addr = (uint16_t)entry;
    *sp-- = (uint8_t)(entry_addr & 0xFFU);
    *sp-- = (uint8_t)((entry_addr >> 8) & 0xFFU);

    *sp-- = 0x00; // r0
    *sp-- = 0x00; // SREG
    *sp-- = 0x00; // r1
    for (uint8_t r = 2; r <= 31; r++) {
        *sp-- = 0x00;
    }

    tcb_t *t = &tasks[slot];
    t->sp = sp;
    t->stack_base = stack;
    t->stack_size = stack_size;
    t->wake_tick = 0;
    t->cpu_ticks = 0;
    t->wait_obj = NULL;
    t->priority = priority;
    t->id = (uint8_t)slot;
    t->state = TASK_READY;

    uint8_t n = 0;
    if (name != NULL) {
        while (n < (TASK_NAME_LEN - 1U) && name[n] != '\0') {
            t->name[n] = name[n];
            n++;
        }
    }
    t->name[n] = '\0';

    SREG = sreg;
    return slot;
}

bool task_kill(uint8_t id) {
    if (id == 0 || id >= MAX_TASKS) {
        return false;
    }

    uint8_t sreg = SREG;
    cli();
    if (tasks[id].state == TASK_UNUSED) {
        SREG = sreg;
        return false;
    }

    tasks[id].state = TASK_UNUSED;
    tasks[id].wait_obj = NULL;

    for (mutex_t *m = mutex_list; m != NULL; m = m->next) {
        if (m->locked && m->owner == id) {
            m->locked = false;
            m->owner = 0xFFU;
            for (uint8_t i = 0; i < MAX_TASKS; i++) {
                if (tasks[i].state == TASK_BLOCKED && tasks[i].wait_obj == m) {
                    tasks[i].wait_obj = NULL;
                    tasks[i].state = TASK_READY;
                }
            }
        }
    }

    if (id == current_task) {
        yield();
    }

    SREG = sreg;
    return true;
}

__attribute__((naked)) void yield(void) {
    SAVE_CONTEXT();
    __asm__ __volatile__(
        "ldi  r24, 0                \n\t"
        "call kernel_schedule       \n\t"
    );
    RESTORE_CONTEXT_AND_RETI();
}

ISR(TIMER1_COMPA_vect, ISR_NAKED) {
    SAVE_CONTEXT();
    __asm__ __volatile__(
        "ldi  r24, 1                \n\t"
        "call kernel_schedule       \n\t"
    );
    RESTORE_CONTEXT_AND_RETI();
}

void task_sleep(uint32_t ms) {
    if (ms == 0) {
        yield();
        return;
    }

    uint8_t sreg = SREG;
    cli();
    tasks[current_task].wake_tick = g_system_ticks + ms;
    tasks[current_task].wait_obj = NULL;
    tasks[current_task].state = TASK_BLOCKED;
    yield();
    SREG = sreg;
}

void kernel_start(void) {
    cli();

    uint8_t first = 0;
    uint8_t best_prio = 0;
    for (uint8_t i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_READY && tasks[i].priority >= best_prio) {
            best_prio = tasks[i].priority;
            first = i;
        }
    }

    current_task = first;
    tasks[current_task].state = TASK_RUNNING;
    g_current_sp = tasks[current_task].sp;

    timer1_init();

    RESTORE_CONTEXT_AND_RETI();
    __builtin_unreachable();
}

void kernel_reboot(void) {
    cli();
    wdt_enable(WDTO_15MS);
    for (;;) {
    }
}

void mutex_init(mutex_t *m) {
    uint8_t sreg = SREG;
    cli();
    m->locked = false;
    m->owner = 0xFFU;
    bool found = false;
    for (mutex_t *cur = mutex_list; cur != NULL; cur = cur->next) {
        if (cur == m) {
            found = true;
            break;
        }
    }
    if (!found) {
        m->next = mutex_list;
        mutex_list = m;
    }
    SREG = sreg;
}

void mutex_lock(mutex_t *m) {
    for (;;) {
        uint8_t sreg = SREG;
        cli();
        if (!m->locked) {
            m->locked = true;
            m->owner = current_task;
            SREG = sreg;
            return;
        }
        tasks[current_task].wait_obj = m;
        tasks[current_task].state = TASK_BLOCKED;
        yield();
        SREG = sreg;
    }
}

void mutex_unlock(mutex_t *m) {
    uint8_t sreg = SREG;
    cli();
    if (m->locked && m->owner == current_task) {
        m->locked = false;
        m->owner = 0xFFU;

        bool woke_higher = false;
        for (uint8_t i = 0; i < MAX_TASKS; i++) {
            if (tasks[i].state == TASK_BLOCKED && tasks[i].wait_obj == m) {
                tasks[i].wait_obj = NULL;
                tasks[i].state = TASK_READY;
                if (tasks[i].priority > tasks[current_task].priority) {
                    woke_higher = true;
                }
            }
        }
        if (woke_higher) {
            yield();
        }
    }
    SREG = sreg;
}

void sem_init(sem_t *s, uint8_t initial_count, uint8_t max_count) {
    uint8_t sreg = SREG;
    cli();
    s->count = initial_count;
    s->max_count = max_count;
    SREG = sreg;
}

bool sem_trywait(sem_t *s) {
    uint8_t sreg = SREG;
    cli();
    if (s->count > 0U) {
        s->count--;
        SREG = sreg;
        return true;
    }
    SREG = sreg;
    return false;
}

void sem_wait(sem_t *s) {
    for (;;) {
        uint8_t sreg = SREG;
        cli();
        if (s->count > 0U) {
            s->count--;
            SREG = sreg;
            return;
        }
        tasks[current_task].wait_obj = s;
        tasks[current_task].state = TASK_BLOCKED;
        yield();
        SREG = sreg;
    }
}

void sem_post(sem_t *s) {
    uint8_t sreg = SREG;
    cli();
    if (s->count < s->max_count) {
        s->count++;
    }

    // Wake highest-priority blocked waiter so it can claim the incremented count
    int8_t best_waiter = -1;
    uint8_t best_prio = 0;
    for (uint8_t i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_BLOCKED && tasks[i].wait_obj == s) {
            if (best_waiter < 0 || tasks[i].priority > best_prio) {
                best_waiter = (int8_t)i;
                best_prio = tasks[i].priority;
            }
        }
    }

    if (best_waiter >= 0) {
        tasks[best_waiter].wait_obj = NULL;
        tasks[best_waiter].state = TASK_READY;
    }
    SREG = sreg;
}

const tcb_t *kernel_get_tcb(uint8_t id) {
    if (id >= MAX_TASKS) {
        return NULL;
    }
    return &tasks[id];
}

uint8_t kernel_current_task_id(void) {
    return current_task;
}

uint16_t kernel_task_stack_used(uint8_t id) {
    if (id >= MAX_TASKS || tasks[id].state == TASK_UNUSED || tasks[id].stack_base == NULL) {
        return 0;
    }
    uint16_t unused = 0;
    const uint8_t *base = tasks[id].stack_base;
    uint16_t size = tasks[id].stack_size;
    while (unused < size && base[unused] == STACK_CANARY) {
        unused++;
    }
    return size - unused;
}

void kernel_get_static_mem(uint16_t *data_bytes, uint16_t *bss_bytes, uint16_t *total_sram) {
    if (data_bytes) {
        *data_bytes = (uint16_t)(&__data_end - &__data_start);
    }
    if (bss_bytes) {
        *bss_bytes = (uint16_t)(&__bss_end - &__bss_start);
    }
    if (total_sram) {
        *total_sram = (uint16_t)(RAMEND - RAMSTART + 1U);
    }
}
