#include "vm.h"
#include "app.h"
#include "console.h"
#include "eeprom_fs.h"
#include "hw.h"
#include "kernel.h"
#include "slab.h"
#include "timer.h"
#include <avr/pgmspace.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define VM_STACK_CAP 16U
#define VM_VARS_CAP  8U
#define VM_LOOPS_CAP 4U
#define VM_TOK_MAX   16U

typedef struct {
    uint16_t start_pc;
    int16_t count; // >= 0 for TIMES loop, -1 for BEGIN..UNTIL
} vm_loop_t;

typedef struct {
    bool from_eeprom;
    const char *ram_str;
    eepfs_entry_t eep;
    uint16_t len;
} vm_src_t;

typedef struct {
    int16_t *stk0;
    int16_t *stk1;
    int16_t *vars;
    vm_loop_t *loops;
    uint8_t sp;
    uint8_t lp;
    bool err;
} vm_ctx_t;

static void vm_put_i16(int16_t v) {
    console_lock();
    if (v < 0) {
        console_putc('-');
        // Handle INT16_MIN safely in uint32_t
        console_put_u32((uint32_t)(-(int32_t)v));
    } else {
        console_put_u32((uint32_t)v);
    }
    console_putc(' ');
    console_unlock();
}

static bool vm_push(vm_ctx_t *ctx, int16_t val) {
    if (ctx->sp >= VM_STACK_CAP) {
        console_puts_p(PSTR("\nVM err: stack overflow\n"));
        ctx->err = true;
        return false;
    }
    if (ctx->sp < 8U) {
        ctx->stk0[ctx->sp] = val;
    } else {
        ctx->stk1[ctx->sp - 8U] = val;
    }
    ctx->sp++;
    return true;
}

static bool vm_pop(vm_ctx_t *ctx, int16_t *val) {
    if (ctx->sp == 0U) {
        console_puts_p(PSTR("\nVM err: stack underflow\n"));
        ctx->err = true;
        return false;
    }
    ctx->sp--;
    *val = (ctx->sp < 8U) ? ctx->stk0[ctx->sp] : ctx->stk1[ctx->sp - 8U];
    return true;
}

static bool vm_peek(vm_ctx_t *ctx, int16_t *val) {
    if (ctx->sp == 0U) {
        console_puts_p(PSTR("\nVM err: stack underflow\n"));
        ctx->err = true;
        return false;
    }
    uint8_t top = (uint8_t)(ctx->sp - 1U);
    *val = (top < 8U) ? ctx->stk0[top] : ctx->stk1[top - 8U];
    return true;
}

static char src_char_at(const vm_src_t *src, uint16_t pos) {
    if (pos >= src->len) {
        return '\0';
    }
    if (!src->from_eeprom) {
        return src->ram_str[pos];
    }
    uint8_t b = 0;
    if (eepfs_read_chunk(&src->eep, pos, &b, 1U) == 0U) {
        return '\0';
    }
    return (char)b;
}

static bool next_token(const vm_src_t *src, uint16_t *pc, char *tok, uint8_t max_len) {
    while (*pc < src->len) {
        char c = src_char_at(src, *pc);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            (*pc)++;
            continue;
        }
        if (c == '#') {
            while (*pc < src->len && src_char_at(src, *pc) != '\n') {
                (*pc)++;
            }
            continue;
        }
        break;
    }
    if (*pc >= src->len) {
        return false;
    }

    uint8_t n = 0;
    while (*pc < src->len) {
        char c = src_char_at(src, *pc);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#') {
            break;
        }
        if (n < (uint8_t)(max_len - 1U)) {
            tok[n++] = c;
        }
        (*pc)++;
    }
    tok[n] = '\0';
    return n > 0U;
}

static bool parse_i16(const char *s, int16_t *out) {
    if (s == NULL || *s == '\0') {
        return false;
    }
    bool neg = false;
    if (*s == '-') {
        neg = true;
        s++;
    } else if (*s == '+') {
        s++;
    }
    if (*s == '\0') {
        return false;
    }
    int32_t acc = 0;
    while (*s) {
        if (*s < '0' || *s > '9') {
            return false;
        }
        acc = acc * 10L + (*s - '0');
        if (acc > 32768L) {
            return false;
        }
        s++;
    }
    if (neg) {
        acc = -acc;
    }
    if (acc < -32768L || acc > 32767L) {
        return false;
    }
    *out = (int16_t)acc;
    return true;
}

static bool skip_to_matching(const vm_src_t *src, uint16_t *pc,
                             PGM_P open_kw, PGM_P close_kw) {
    char tok[VM_TOK_MAX];
    uint8_t depth = 1;
    while (next_token(src, pc, tok, sizeof(tok))) {
        if (strcasecmp_P(tok, open_kw) == 0) {
            depth++;
        } else if (strcasecmp_P(tok, close_kw) == 0) {
            depth--;
            if (depth == 0U) {
                return true;
            }
        }
    }
    return false;
}

static bool vm_exec_source(const vm_src_t *src, bool allow_ctrl_c) {
    vm_ctx_t ctx;
    ctx.stk0 = (int16_t *)slab_alloc();
    ctx.stk1 = (int16_t *)slab_alloc();
    ctx.vars = (int16_t *)slab_alloc();
    ctx.loops = (vm_loop_t *)slab_alloc();
    ctx.sp = 0;
    ctx.lp = 0;
    ctx.err = false;

    if (!ctx.stk0 || !ctx.stk1 || !ctx.vars || !ctx.loops) {
        console_puts_p(PSTR("VM err: slab OOM\n"));
        slab_free(ctx.stk0);
        slab_free(ctx.stk1);
        slab_free(ctx.vars);
        slab_free(ctx.loops);
        return false;
    }

    uint16_t pc = 0;
    char tok[VM_TOK_MAX];

    while (!ctx.err && next_token(src, &pc, tok, sizeof(tok))) {
        if (allow_ctrl_c) {
            char rx = 0;
            if (console_try_getc(&rx) && rx == 0x03) {
                console_puts_p(PSTR("\n^C\n"));
                break;
            }
        }

        int16_t lit = 0;
        if (parse_i16(tok, &lit)) {
            vm_push(&ctx, lit);
            continue;
        }

        // Variable access: V0..V7 (push), !0..!7 (store)
        if ((tok[0] == 'V' || tok[0] == 'v') && tok[1] >= '0' && tok[1] <= '7' && tok[2] == '\0') {
            vm_push(&ctx, ctx.vars[(uint8_t)(tok[1] - '0')]);
            continue;
        }
        if (tok[0] == '!' && tok[1] >= '0' && tok[1] <= '7' && tok[2] == '\0') {
            int16_t v = 0;
            if (vm_pop(&ctx, &v)) {
                ctx.vars[(uint8_t)(tok[1] - '0')] = v;
            }
            continue;
        }

        // Stack ops
        if (strcasecmp_P(tok, PSTR("DUP")) == 0) {
            int16_t a = 0;
            if (vm_peek(&ctx, &a)) { vm_push(&ctx, a); }
        } else if (strcasecmp_P(tok, PSTR("DROP")) == 0) {
            int16_t a = 0;
            vm_pop(&ctx, &a);
        } else if (strcasecmp_P(tok, PSTR("SWAP")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) {
                vm_push(&ctx, a);
                vm_push(&ctx, b);
            }
        } else if (strcasecmp_P(tok, PSTR("OVER")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) {
                vm_push(&ctx, b);
                vm_push(&ctx, a);
                vm_push(&ctx, b);
            }
        } else if (strcmp_P(tok, PSTR("+")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) { vm_push(&ctx, (int16_t)(b + a)); }
        } else if (strcmp_P(tok, PSTR("-")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) { vm_push(&ctx, (int16_t)(b - a)); }
        } else if (strcmp_P(tok, PSTR("*")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) { vm_push(&ctx, (int16_t)(b * a)); }
        } else if (strcmp_P(tok, PSTR("/")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) {
                if (a == 0) {
                    console_puts_p(PSTR("\nVM err: div0\n"));
                    ctx.err = true;
                } else {
                    vm_push(&ctx, (int16_t)(b / a));
                }
            }
        } else if (strcmp_P(tok, PSTR("%")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) {
                if (a == 0) {
                    console_puts_p(PSTR("\nVM err: div0\n"));
                    ctx.err = true;
                } else {
                    vm_push(&ctx, (int16_t)(b % a));
                }
            }
        } else if (strcmp_P(tok, PSTR("=")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) { vm_push(&ctx, (b == a) ? 1 : 0); }
        } else if (strcmp_P(tok, PSTR("<")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) { vm_push(&ctx, (b < a) ? 1 : 0); }
        } else if (strcmp_P(tok, PSTR(">")) == 0) {
            int16_t a = 0, b = 0;
            if (vm_pop(&ctx, &a) && vm_pop(&ctx, &b)) { vm_push(&ctx, (b > a) ? 1 : 0); }
        } else if (strcasecmp_P(tok, PSTR("NOT")) == 0) {
            int16_t a = 0;
            if (vm_pop(&ctx, &a)) { vm_push(&ctx, (a == 0) ? 1 : 0); }
        } else if (strcmp_P(tok, PSTR(".")) == 0) {
            int16_t a = 0;
            if (vm_pop(&ctx, &a)) { vm_put_i16(a); }
        } else if (strcasecmp_P(tok, PSTR("EMIT")) == 0) {
            int16_t a = 0;
            if (vm_pop(&ctx, &a)) {
                console_lock();
                console_putc((char)a);
                console_unlock();
            }
        } else if (strcasecmp_P(tok, PSTR("CR")) == 0) {
            console_puts_p(PSTR("\n"));
        } else if (strcasecmp_P(tok, PSTR("MS")) == 0) {
            int16_t ms = 0;
            if (vm_pop(&ctx, &ms) && ms > 0) {
                task_sleep((uint32_t)ms);
            }
        } else if (strcasecmp_P(tok, PSTR("TICK")) == 0) {
            vm_push(&ctx, (int16_t)(timer_get_ticks() & 0x7FFFU));
        } else if (strcasecmp_P(tok, PSTR("ADC")) == 0) {
            int16_t ch = 0;
            if (vm_pop(&ctx, &ch)) {
                vm_push(&ctx, (int16_t)hw_adc_read((uint8_t)ch));
            }
        } else if (strcasecmp_P(tok, PSTR("PINOUT")) == 0) {
            int16_t pin = 0, val = 0;
            if (vm_pop(&ctx, &pin) && vm_pop(&ctx, &val)) {
                hw_gpio_write((uint8_t)pin, (val != 0) ? 1U : 0U);
            }
        } else if (strcasecmp_P(tok, PSTR("PININ")) == 0) {
            int16_t pin = 0;
            if (vm_pop(&ctx, &pin)) {
                hw_gpio_mode((uint8_t)pin, HW_GPIO_IN);
                vm_push(&ctx, (int16_t)hw_gpio_read((uint8_t)pin));
            }
        } else if (strcasecmp_P(tok, PSTR("PWM")) == 0) {
            int16_t pin = 0, duty = 0;
            if (vm_pop(&ctx, &pin) && vm_pop(&ctx, &duty)) {
                hw_pwm_set((uint8_t)pin, (uint8_t)duty);
            }
        } else if (strcasecmp_P(tok, PSTR("LED")) == 0) {
            int16_t val = 0;
            if (vm_pop(&ctx, &val)) {
                app_led_set_mode(val ? LED_MODE_ON : LED_MODE_OFF);
            }
        } else if (strcasecmp_P(tok, PSTR("TIMES")) == 0) {
            int16_t cnt = 0;
            if (!vm_pop(&ctx, &cnt)) {
                break;
            }
            if (cnt <= 0) {
                if (!skip_to_matching(src, &pc, PSTR("TIMES"), PSTR("NEXT"))) {
                    console_puts_p(PSTR("\nVM err: missing NEXT\n"));
                    ctx.err = true;
                }
            } else if (ctx.lp >= VM_LOOPS_CAP) {
                console_puts_p(PSTR("\nVM err: loop depth\n"));
                ctx.err = true;
            } else {
                ctx.loops[ctx.lp].start_pc = pc;
                ctx.loops[ctx.lp].count = cnt;
                ctx.lp++;
            }
        } else if (strcasecmp_P(tok, PSTR("NEXT")) == 0) {
            if (ctx.lp == 0U || ctx.loops[ctx.lp - 1U].count < 0) {
                console_puts_p(PSTR("\nVM err: stray NEXT\n"));
                ctx.err = true;
            } else {
                vm_loop_t *lf = &ctx.loops[ctx.lp - 1U];
                lf->count--;
                if (lf->count > 0) {
                    pc = lf->start_pc;
                } else {
                    ctx.lp--;
                }
            }
        } else if (strcasecmp_P(tok, PSTR("BEGIN")) == 0) {
            if (ctx.lp >= VM_LOOPS_CAP) {
                console_puts_p(PSTR("\nVM err: loop depth\n"));
                ctx.err = true;
            } else {
                ctx.loops[ctx.lp].start_pc = pc;
                ctx.loops[ctx.lp].count = -1;
                ctx.lp++;
            }
        } else if (strcasecmp_P(tok, PSTR("UNTIL")) == 0) {
            int16_t cond = 0;
            if (ctx.lp == 0U || ctx.loops[ctx.lp - 1U].count != -1) {
                console_puts_p(PSTR("\nVM err: stray UNTIL\n"));
                ctx.err = true;
            } else if (vm_pop(&ctx, &cond)) {
                if (cond == 0) {
                    pc = ctx.loops[ctx.lp - 1U].start_pc;
                } else {
                    ctx.lp--;
                }
            }
        } else if (strcasecmp_P(tok, PSTR("IF")) == 0) {
            int16_t cond = 0;
            if (vm_pop(&ctx, &cond) && cond == 0) {
                if (!skip_to_matching(src, &pc, PSTR("IF"), PSTR("THEN"))) {
                    console_puts_p(PSTR("\nVM err: missing THEN\n"));
                    ctx.err = true;
                }
            }
        } else if (strcasecmp_P(tok, PSTR("THEN")) == 0) {
            // No-op marker when IF branch executed
        } else {
            console_lock();
            console_puts_p(PSTR("\nVM unknown: "));
            console_puts(tok);
            console_puts_p(PSTR("\n"));
            console_unlock();
            ctx.err = true;
        }
    }

    slab_free(ctx.stk0);
    slab_free(ctx.stk1);
    slab_free(ctx.vars);
    slab_free(ctx.loops);
    return !ctx.err;
}

bool vm_run_inline(const char *code, bool allow_ctrl_c) {
    if (code == NULL) {
        return false;
    }
    vm_src_t src;
    src.from_eeprom = false;
    src.ram_str = code;
    src.len = (uint16_t)strlen(code);
    return vm_exec_source(&src, allow_ctrl_c);
}

bool vm_run_file(const char *filename, bool allow_ctrl_c) {
    vm_src_t src;
    if (!eepfs_find(filename, NULL, &src.eep)) {
        console_puts_p(PSTR("Script not found\n"));
        return false;
    }
    if (!eepfs_verify_entry(&src.eep)) {
        console_puts_p(PSTR("Script CRC error\n"));
        return false;
    }
    src.from_eeprom = true;
    src.ram_str = NULL;
    src.len = src.eep.length;
    return vm_exec_source(&src, allow_ctrl_c);
}
