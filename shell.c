#include "shell.h"
#include "app.h"
#include "console.h"
#include "kernel.h"
#include "timer.h"
#include "eeprom_fs.h"
#include <avr/pgmspace.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define SHELL_LINE_MAX 64U
#define SHELL_MAX_ARGS 8U

static char line_buf[SHELL_LINE_MAX];
static char *argv_buf[SHELL_MAX_ARGS];

static void put_spaces(uint8_t count) {
    while (count--) {
        console_putc(' ');
    }
}

static void put_u32_padded(uint32_t v, uint8_t width) {
    char tmp[11];
    uint8_t len = 0;
    if (v == 0) {
        tmp[len++] = '0';
    } else {
        while (v > 0 && len < sizeof(tmp)) {
            tmp[len++] = (char)('0' + (v % 10U));
            v /= 10U;
        }
    }
    if (width > len) {
        put_spaces((uint8_t)(width - len));
    }
    while (len > 0) {
        console_putc(tmp[--len]);
    }
}

static void put_u8_2d(uint8_t v) {
    console_putc((char)('0' + ((v / 10U) % 10U)));
    console_putc((char)('0' + (v % 10U)));
}

static void put_u16_3d(uint16_t v) {
    console_putc((char)('0' + ((v / 100U) % 10U)));
    console_putc((char)('0' + ((v / 10U) % 10U)));
    console_putc((char)('0' + (v % 10U)));
}

static uint8_t parse_u8(const char *s, bool *ok) {
    if (s == NULL || *s == '\0') {
        *ok = false;
        return 0;
    }
    uint16_t acc = 0;
    while (*s) {
        if (*s < '0' || *s > '9') {
            *ok = false;
            return 0;
        }
        acc = (uint16_t)(acc * 10U + (uint8_t)(*s - '0'));
        if (acc > 255U) {
            *ok = false;
            return 0;
        }
        s++;
    }
    *ok = true;
    return (uint8_t)acc;
}

uint8_t shell_tokenize(char *line, char **argv, uint8_t max_args) {
    uint8_t argc = 0;
    char *p = line;

    while (*p != '\0' && argc < max_args) {
        while (*p == ' ' || *p == '\t') {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }
    }
    return argc;
}

static void cmd_help(void) {
    console_puts_p(PSTR(
        "Commands:\n"
        "  help              Show this help\n"
        "  ps                List tasks, states, prio, CPU ticks\n"
        "  mem               Show SRAM usage & stack high-water marks\n"
        "  uptime            Show system uptime (Timer1 1ms tick)\n"
        "  led <on|off|blink>Control onboard LED task/pin\n"
        "  demo <on|off>     Toggle preemptive math/logger task\n"
        "  kill <id>         Terminate task by ID\n"
        "  ls                List files in 1KB EEPROM\n"
        "  cat <name>        Read file from EEPROM\n"
        "  write <name> ...  Write text file to EEPROM\n"
        "  rm <name>         Delete file from EEPROM\n"
        "  format            Erase & format EEPROM filesystem\n"
        "  clear             Clear terminal screen\n"
    ));
}

static void cmd_ps(void) {
    console_lock();
    console_puts_p(PSTR("ID  NAME     STATE PRIO  TICKS(ms)\n"));
    for (uint8_t i = 0; i < MAX_TASKS; i++) {
        const tcb_t *t = kernel_get_tcb(i);
        if (t == NULL || t->state == TASK_UNUSED) {
            continue;
        }
        put_u32_padded(t->id, 2);
        put_spaces(2);

        uint8_t nlen = 0;
        while (nlen < (TASK_NAME_LEN - 1U) && t->name[nlen] != '\0') {
            console_putc(t->name[nlen++]);
        }
        put_spaces((uint8_t)(9U - nlen));

        switch (t->state) {
            case TASK_RUNNING: console_puts_p(PSTR("RUN   ")); break;
            case TASK_READY:   console_puts_p(PSTR("RDY   ")); break;
            case TASK_BLOCKED: console_puts_p(PSTR("BLK   ")); break;
            default:           console_puts_p(PSTR("???   ")); break;
        }

        put_u32_padded(t->priority, 4);
        put_spaces(2);
        put_u32_padded(t->cpu_ticks, 9);
        console_putc('\r');
        console_putc('\n');
    }
    console_unlock();
}

static void cmd_mem(void) {
    uint16_t data_b = 0, bss_b = 0, total_b = 0;
    kernel_get_static_mem(&data_b, &bss_b, &total_b);
    uint16_t static_used = (uint16_t)(data_b + bss_b);
    uint16_t free_ram = (total_b > static_used) ? (uint16_t)(total_b - static_used) : 0U;

    console_lock();
    console_puts_p(PSTR("SRAM: data="));
    console_put_u32(data_b);
    console_puts_p(PSTR("B bss="));
    console_put_u32(bss_b);
    console_puts_p(PSTR("B used="));
    console_put_u32(static_used);
    console_putc('/');
    console_put_u32(total_b);
    console_puts_p(PSTR("B free="));
    console_put_u32(free_ram);
    console_puts_p(PSTR("B\n"));

    console_puts_p(PSTR("Stack High-Water Marks (0xAA canary):\n"));
    for (uint8_t i = 0; i < MAX_TASKS; i++) {
        const tcb_t *t = kernel_get_tcb(i);
        if (t == NULL || t->state == TASK_UNUSED) {
            continue;
        }
        uint16_t used = kernel_task_stack_used(i);
        console_puts_p(PSTR("  ["));
        console_put_u32(t->id);
        console_puts_p(PSTR("] "));
        uint8_t nlen = 0;
        while (nlen < (TASK_NAME_LEN - 1U) && t->name[nlen] != '\0') {
            console_putc(t->name[nlen++]);
        }
        put_spaces((uint8_t)(8U - nlen));
        put_u32_padded(used, 3);
        console_putc('/');
        put_u32_padded(t->stack_size, 3);
        console_puts_p(PSTR(" B\n"));
    }
    console_unlock();
}

static void cmd_uptime(void) {
    uint32_t ms = timer_get_ticks();
    uint32_t total_sec = ms / 1000UL;
    uint16_t rem_ms = (uint16_t)(ms % 1000UL);
    uint8_t sec = (uint8_t)(total_sec % 60UL);
    uint8_t min = (uint8_t)((total_sec / 60UL) % 60UL);
    uint32_t hrs = total_sec / 3600UL;

    console_lock();
    console_puts_p(PSTR("Uptime: "));
    console_put_u32(hrs);
    console_putc(':');
    put_u8_2d(min);
    console_putc(':');
    put_u8_2d(sec);
    console_putc('.');
    put_u16_3d(rem_ms);
    console_puts_p(PSTR(" ("));
    console_put_u32(ms);
    console_puts_p(PSTR(" ms)\n"));
    console_unlock();
}

static void cmd_led(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: led <on|off|blink>\n"));
        return;
    }
    if (strcmp_P(argv[1], PSTR("on")) == 0) {
        app_led_set_mode(LED_MODE_ON);
        console_puts_p(PSTR("LED: ON\n"));
    } else if (strcmp_P(argv[1], PSTR("off")) == 0) {
        app_led_set_mode(LED_MODE_OFF);
        console_puts_p(PSTR("LED: OFF\n"));
    } else if (strcmp_P(argv[1], PSTR("blink")) == 0) {
        app_led_set_mode(LED_MODE_BLINK);
        console_puts_p(PSTR("LED: BLINK\n"));
    } else {
        console_puts_p(PSTR("Usage: led <on|off|blink>\n"));
    }
}

static void cmd_demo(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_lock();
        console_puts_p(PSTR("Demo task: "));
        console_puts_p(app_demo_is_running() ? PSTR("RUNNING\n") : PSTR("STOPPED\n"));
        console_unlock();
        return;
    }
    if (strcmp_P(argv[1], PSTR("on")) == 0) {
        if (app_demo_start()) {
            console_puts_p(PSTR("Demo task started\n"));
        } else {
            console_puts_p(PSTR("Demo task already running or no slot\n"));
        }
    } else if (strcmp_P(argv[1], PSTR("off")) == 0) {
        if (app_demo_stop()) {
            console_puts_p(PSTR("Demo task stopped\n"));
        } else {
            console_puts_p(PSTR("Demo task not running\n"));
        }
    } else {
        console_puts_p(PSTR("Usage: demo <on|off>\n"));
    }
}

static void cmd_kill(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: kill <id>\n"));
        return;
    }
    bool ok = false;
    uint8_t id = parse_u8(argv[1], &ok);
    if (!ok) {
        console_puts_p(PSTR("Invalid task ID\n"));
        return;
    }
    if (id == 0 || id == kernel_current_task_id()) {
        console_puts_p(PSTR("Cannot kill idle or shell\n"));
        return;
    }
    if (task_kill(id)) {
        console_lock();
        console_puts_p(PSTR("Killed task "));
        console_put_u32(id);
        console_puts_p(PSTR("\n"));
        console_unlock();
    } else {
        console_puts_p(PSTR("Task not active\n"));
    }
}

static void cmd_ls(void) {
    console_lock();
    console_puts_p(PSTR("SLOT  NAME    LEN   OFF\n"));
    eepfs_entry_t e;
    uint8_t count = 0;
    for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
        if (eepfs_read_slot(s, &e)) {
            count++;
            put_u32_padded(s, 2);
            put_spaces(4);
            uint8_t n = 0;
            while (n < EEPFS_NAME_LEN && e.name[n] != '\0') {
                console_putc(e.name[n++]);
            }
            put_spaces((uint8_t)(8U - n));
            put_u32_padded(e.length, 4);
            put_spaces(2);
            put_u32_padded(e.offset, 4);
            console_putc('\r');
            console_putc('\n');
        }
    }
    if (count == 0) {
        console_puts_p(PSTR("(empty)\n"));
    }
    console_puts_p(PSTR("EEPROM used="));
    console_put_u32(eepfs_used_bytes());
    console_putc('/');
    console_put_u32(EEPFS_DATA_SIZE);
    console_puts_p(PSTR("B free="));
    console_put_u32(eepfs_free_bytes());
    console_puts_p(PSTR("B\n"));
    console_unlock();
}

static void cmd_cat(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: cat <name>\n"));
        return;
    }
    eepfs_entry_t e;
    if (!eepfs_find(argv[1], NULL, &e)) {
        console_puts_p(PSTR("File not found\n"));
        return;
    }

    uint8_t chunk[16];
    uint16_t pos = 0;
    console_lock();
    while (pos < e.length) {
        uint16_t n = eepfs_read_chunk(&e, pos, chunk, sizeof(chunk));
        if (n == 0) {
            break;
        }
        for (uint16_t i = 0; i < n; i++) {
            char ch = (char)chunk[i];
            if (ch == '\n') {
                console_putc('\r');
            }
            console_putc(ch);
        }
        pos = (uint16_t)(pos + n);
    }
    console_puts_p(PSTR("\n"));
    console_unlock();
}

static void cmd_write(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: write <name> [text...]\n"));
        return;
    }

    // Preserve filename safely on stack (<= 6 chars) before reusing line_buf[0..]
    char fname[EEPFS_NAME_LEN + 2U];
    uint8_t fn_len = 0;
    while (fn_len < (sizeof(fname) - 1U) && argv[1][fn_len] != '\0') {
        fname[fn_len] = argv[1][fn_len];
        fn_len++;
    }
    fname[fn_len] = '\0';

    // Compact argv[2..argc-1] in-place into line_buf (write cursor stays >= 8 bytes behind read ptr)
    uint16_t len = 0;
    for (uint8_t i = 2; i < argc; i++) {
        if (i > 2 && len < SHELL_LINE_MAX) {
            line_buf[len++] = ' ';
        }
        const char *w = argv[i];
        while (*w != '\0' && len < SHELL_LINE_MAX) {
            line_buf[len++] = *w++;
        }
    }

    eepfs_status_t st = eepfs_write(fname, (const uint8_t *)line_buf, len);
    switch (st) {
        case EEPFS_OK:
            console_lock();
            console_puts_p(PSTR("Saved "));
            console_put_u32(len);
            console_puts_p(PSTR(" B\n"));
            console_unlock();
            break;
        case EEPFS_ERR_BAD_NAME:
            console_puts_p(PSTR("Err: name must be 1..6 chars\n"));
            break;
        case EEPFS_ERR_NO_SLOT:
            console_puts_p(PSTR("Err: max 8 files reached\n"));
            break;
        default:
            console_puts_p(PSTR("Err: EEPROM full\n"));
            break;
    }
}

static void cmd_rm(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: rm <name>\n"));
        return;
    }
    if (eepfs_rm(argv[1]) == EEPFS_OK) {
        console_puts_p(PSTR("Removed\n"));
    } else {
        console_puts_p(PSTR("File not found\n"));
    }
}

static void shell_dispatch(uint8_t argc, char **argv) {
    if (argc == 0) {
        return;
    }

    if (strcmp_P(argv[0], PSTR("help")) == 0) {
        cmd_help();
    } else if (strcmp_P(argv[0], PSTR("ps")) == 0) {
        cmd_ps();
    } else if (strcmp_P(argv[0], PSTR("mem")) == 0) {
        cmd_mem();
    } else if (strcmp_P(argv[0], PSTR("uptime")) == 0) {
        cmd_uptime();
    } else if (strcmp_P(argv[0], PSTR("led")) == 0) {
        cmd_led(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("demo")) == 0) {
        cmd_demo(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("kill")) == 0) {
        cmd_kill(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("ls")) == 0) {
        cmd_ls();
    } else if (strcmp_P(argv[0], PSTR("cat")) == 0) {
        cmd_cat(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("write")) == 0) {
        cmd_write(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("rm")) == 0) {
        cmd_rm(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("format")) == 0) {
        eepfs_format();
        console_puts_p(PSTR("EEPROM formatted\n"));
    } else if (strcmp_P(argv[0], PSTR("clear")) == 0) {
        console_clear();
    } else {
        console_lock();
        console_puts_p(PSTR("Unknown: "));
        console_puts(argv[0]);
        console_puts_p(PSTR(" (try 'help')\n"));
        console_unlock();
    }
}

static void print_banner_and_prompt(void) {
    console_clear();
    console_puts_p(PSTR(
        "========================================\n"
        "  ArduMini OS v1.0 (ATmega328P)\n"
        "  Preemptive Kernel | EEPROM FS | Shell\n"
        "========================================\n"
        "Type 'help' for commands.\n\n"
    ));
    console_puts_p(PSTR("ardumini> "));
}

void shell_task(void) {
    print_banner_and_prompt();

    uint8_t line_len = 0;
    char prev_rx = 0;

    for (;;) {
        char c = 0;
        if (!console_try_getc(&c)) {
            task_sleep(2); // Yield CPU & let idle sleep until input arrives
            continue;
        }

        do {
            if (c == '\r' || c == '\n') {
                if (c == '\n' && prev_rx == '\r') {
                    prev_rx = c;
                    continue;
                }
                console_puts_p(PSTR("\n"));
                line_buf[line_len] = '\0';
                uint8_t argc = shell_tokenize(line_buf, argv_buf, SHELL_MAX_ARGS);
                shell_dispatch(argc, argv_buf);
                line_len = 0;
                console_puts_p(PSTR("ardumini> "));
            } else if (c == '\b' || c == 0x7F) {
                if (line_len > 0) {
                    line_len--;
                    console_puts_p(PSTR("\b \b"));
                }
            } else if (c == 0x0C) { // Ctrl+L clears screen and redraws prompt
                console_clear();
                console_puts_p(PSTR("ardumini> "));
                line_buf[line_len] = '\0';
                console_puts(line_buf);
            } else if (c >= 0x20 && c < 0x7F) {
                if (line_len < (SHELL_LINE_MAX - 1U)) {
                    line_buf[line_len++] = c;
                    console_lock();
                    console_putc(c);
                    console_unlock();
                }
            }
            prev_rx = c;
        } while (console_try_getc(&c));
    }
}
