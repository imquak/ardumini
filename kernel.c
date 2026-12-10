#include "kernel.h"
#include "timer.h"
#include <avr/io.h>
#include <avr/interrupt.h>
#include <stddef.h>

#define IDLE_STACK_SIZE 96U

extern uint8_t __data_start;
extern uint8_t __data_end;
extern uint8_t __bss_start;
extern uint8_t __bss_end;

// Accessed directly from naked inline assembly context switcher
volatile uint8_t * volatile g_current_sp __attribute__((used)) = NULL;

static tcb_t tasks[MAX_TASKS];
static uint8_t current_task = 0;
static uint8_t idle_stack[IDLE_STACK_SIZE];

// Save PC (already on stack) + r0, SREG, r1..r31 onto active task's stack,
// clearing r1 (avr-gcc zero-register invariant) and capturing SP in g_current_sp.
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

// Switch SP to g_current_sp, pop r31..r1, restore SREG (keeping I=0 until reti),
// pop r0, and atomically pop PC + set I=1 via reti.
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
    for (;;) {
        yield();
    }
}

static void task_exit_trampoline(void) {
    task_kill(current_task);
    for (;;) {
        yield();
    }
}

void kernel_schedule_coop(void) __attribute__((used, noinline));
void kernel_schedule_coop(void) {
    if (tasks[current_task].state != TASK_UNUSED) {
        tasks[current_task].sp = (uint8_t *)g_current_sp;
        if (tasks[current_task].state == TASK_RUNNING) {
            tasks[current_task].state = TASK_READY;
        }
    }

    uint8_t next = 0;
    for (uint8_t offset = 1; offset <= MAX_TASKS; offset++) {
        uint8_t idx = (uint8_t)((current_task + offset) % MAX_TASKS);
        if (tasks[idx].state == TASK_READY && idx != 0) {
            next = idx;
            break;
        }
    }

    current_task = next;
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

    // Push safety exit trampoline underneath task entry point (AVR big-endian PC: low first, high second)
    uint16_t exit_addr = (uint16_t)task_exit_trampoline;
    *sp-- = (uint8_t)(exit_addr & 0xFFU);
    *sp-- = (uint8_t)((exit_addr >> 8) & 0xFFU);

    // Push task entry address for initial RETI
    uint16_t entry_addr = (uint16_t)entry;
    *sp-- = (uint8_t)(entry_addr & 0xFFU);
    *sp-- = (uint8_t)((entry_addr >> 8) & 0xFFU);

    // Fake initial register frame matching SAVE_CONTEXT order: r0, SREG, r1..r31
    *sp-- = 0x00; // r0
    *sp-- = 0x00; // SREG
    *sp-- = 0x00; // r1 (zero register)
    for (uint8_t r = 2; r <= 31; r++) {
        *sp-- = 0x00;
    }

    tcb_t *t = &tasks[slot];
    t->sp = sp;
    t->stack_base = stack;
    t->stack_size = stack_size;
    t->cpu_ticks = 0;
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
    if (id == current_task) {
        yield();
    }

    SREG = sreg;
    return true;
}

__attribute__((naked)) void yield(void) {
    SAVE_CONTEXT();
    __asm__ __volatile__(
        "call kernel_schedule_coop  \n\t"
    );
    RESTORE_CONTEXT_AND_RETI();
}

void kernel_start(void) {
    cli();

    uint8_t first = 0;
    for (uint8_t i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_READY) {
            first = i;
            break;
        }
    }

    current_task = first;
    tasks[current_task].state = TASK_RUNNING;
    g_current_sp = tasks[current_task].sp;

    RESTORE_CONTEXT_AND_RETI();
    __builtin_unreachable();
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
