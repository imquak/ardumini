#include "shell.h"
#include "app.h"
#include "console.h"
#include "eeprom_fs.h"
#include "hw.h"
#include "kernel.h"
#include "slab.h"
#include "timer.h"
#include "vm.h"
#include <avr/pgmspace.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define SHELL_LINE_MAX 64U
#define SHELL_MAX_ARGS 8U
#define SHELL_HIST_CAP 3U

static char line_buf[SHELL_LINE_MAX];
static char *argv_buf[SHELL_MAX_ARGS];
static char hist_buf[SHELL_HIST_CAP][SHELL_LINE_MAX];
static uint8_t hist_count = 0;
static uint8_t hist_head = 0; // Next slot to overwrite

static volatile uint8_t cur_line_len = 0;
static volatile bool shell_at_prompt = false;

// Command table stored strictly in Flash (PROGMEM) for lookup and Tab autocomplete
static const char cmd_name_0[]  PROGMEM = "help";
static const char cmd_name_1[]  PROGMEM = "ps";
static const char cmd_name_2[]  PROGMEM = "mem";
static const char cmd_name_3[]  PROGMEM = "uptime";
static const char cmd_name_4[]  PROGMEM = "top";
static const char cmd_name_5[]  PROGMEM = "led";
static const char cmd_name_6[]  PROGMEM = "demo";
static const char cmd_name_7[]  PROGMEM = "kill";
static const char cmd_name_8[]  PROGMEM = "ls";
static const char cmd_name_9[]  PROGMEM = "cat";
static const char cmd_name_10[] PROGMEM = "write";
static const char cmd_name_11[] PROGMEM = "append";
static const char cmd_name_12[] PROGMEM = "mv";
static const char cmd_name_13[] PROGMEM = "hexdump";
static const char cmd_name_14[] PROGMEM = "rm";
static const char cmd_name_15[] PROGMEM = "format";
static const char cmd_name_16[] PROGMEM = "gpio";
static const char cmd_name_17[] PROGMEM = "adc";
static const char cmd_name_18[] PROGMEM = "pwm";
static const char cmd_name_19[] PROGMEM = "vm";
static const char cmd_name_20[] PROGMEM = "run";
static const char cmd_name_21[] PROGMEM = "clear";
static const char cmd_name_22[] PROGMEM = "reboot";

static PGM_P const shell_cmd_names[] PROGMEM = {
    cmd_name_0, cmd_name_1, cmd_name_2, cmd_name_3, cmd_name_4,
    cmd_name_5, cmd_name_6, cmd_name_7, cmd_name_8, cmd_name_9,
    cmd_name_10, cmd_name_11, cmd_name_12, cmd_name_13, cmd_name_14,
    cmd_name_15, cmd_name_16, cmd_name_17, cmd_name_18, cmd_name_19,
    cmd_name_20, cmd_name_21, cmd_name_22
};
#define SHELL_CMD_COUNT (sizeof(shell_cmd_names) / sizeof(shell_cmd_names[0]))

static void put_spaces(uint8_t count) {
    while (count--) {
        console_putc(' ');
    }
}

static void put_hex_u8(uint8_t v) {
    static const char hex[] PROGMEM = "0123456789ABCDEF";
    console_putc((char)pgm_read_byte(&hex[(v >> 4) & 0x0FU]));
    console_putc((char)pgm_read_byte(&hex[v & 0x0FU]));
}

static void put_hex_u16(uint16_t v) {
    put_hex_u8((uint8_t)(v >> 8));
    put_hex_u8((uint8_t)(v & 0xFFU));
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

static bool parse_u8(const char *s, uint8_t *out) {
    if (s == NULL || *s == '\0') {
        return false;
    }
    uint16_t acc = 0;
    while (*s) {
        if (*s < '0' || *s > '9') {
            return false;
        }
        acc = (uint16_t)(acc * 10U + (uint8_t)(*s - '0'));
        if (acc > 255U) {
            return false;
        }
        s++;
    }
    *out = (uint8_t)acc;
    return true;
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

void shell_redraw_prompt(void) {
    console_lock();
    if (shell_at_prompt) {
        console_puts_p(PSTR("ardumini> "));
        for (uint8_t i = 0; i < cur_line_len; i++) {
            console_putc(line_buf[i]);
        }
    }
    console_unlock();
}

static void print_ps_table(void) {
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
}

static void print_mem_summary(void) {
    uint16_t data_b = 0, bss_b = 0, total_b = 0;
    kernel_get_static_mem(&data_b, &bss_b, &total_b);
    uint16_t static_used = (uint16_t)(data_b + bss_b);
    uint16_t free_ram = (total_b > static_used) ? (uint16_t)(total_b - static_used) : 0U;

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

    console_puts_p(PSTR("Slab: "));
    console_put_u32(slab_used_blocks());
    console_putc('/');
    console_put_u32(SLAB_BLOCK_COUNT);
    console_puts_p(PSTR(" blks ("));
    console_put_u32(SLAB_BLOCK_SIZE);
    console_puts_p(PSTR("B)  UART_drop="));
    console_put_u32(console_rx_dropped());
    console_puts_p(PSTR("\n"));
}

static void cmd_help(void) {
    console_puts_p(PSTR(
        "Kernel & System:\n"
        "  help, ps, mem, uptime, top, clear, reboot\n"
        "  led <on|off|blink>, demo <on|off>, kill <id>\n"
        "EEPROM Filesystem (1KB + CRC-8):\n"
        "  ls, cat <f>, write <f> ..., append <f> ...\n"
        "  mv <old> <new>, hexdump <f>, rm <f>, format\n"
        "Hardware & Script VM:\n"
        "  gpio <pin> <in|pullup|out|0|1|read>\n"
        "  adc <0..5>, pwm <3|5|6|11> <0..255>\n"
        "  vm <code...>, run <file> [bg]\n"
        "Keys: Up/Down=History, Tab=Autocomplete, Ctrl+L=Clear\n"
    ));
}

static void cmd_ps(void) {
    console_lock();
    print_ps_table();
    console_unlock();
}

static void cmd_mem(void) {
    console_lock();
    print_mem_summary();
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

static void print_uptime_line(void) {
    uint32_t ms = timer_get_ticks();
    uint32_t total_sec = ms / 1000UL;
    uint16_t rem_ms = (uint16_t)(ms % 1000UL);
    uint8_t sec = (uint8_t)(total_sec % 60UL);
    uint8_t min = (uint8_t)((total_sec / 60UL) % 60UL);
    uint32_t hrs = total_sec / 3600UL;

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
}

static void cmd_uptime(void) {
    console_lock();
    print_uptime_line();
    console_unlock();
}

static void cmd_top(void) {
    console_clear();
    for (;;) {
        console_lock();
        console_puts_p(PSTR("\x1b[H=== ArduMini top (press any key to exit) ===\x1b[K\n"));
        print_uptime_line();
        print_mem_summary();
        console_puts_p(PSTR("\n"));
        print_ps_table();
        console_puts_p(PSTR("\x1b[J"));
        console_unlock();

        for (uint8_t step = 0; step < 20U; step++) {
            char k = 0;
            if (console_try_getc(&k)) {
                console_puts_p(PSTR("\n"));
                return;
            }
            task_sleep(50);
        }
    }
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
        console_puts_p(app_demo_start() ? PSTR("Demo started\n") : PSTR("Already running/no slot\n"));
    } else if (strcmp_P(argv[1], PSTR("off")) == 0) {
        console_puts_p(app_demo_stop() ? PSTR("Demo stopped\n") : PSTR("Demo not running\n"));
    } else {
        console_puts_p(PSTR("Usage: demo <on|off>\n"));
    }
}

static void cmd_kill(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: kill <id>\n"));
        return;
    }
    uint8_t id = 0;
    if (!parse_u8(argv[1], &id)) {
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

static void print_eepfs_err(eepfs_status_t st) {
    switch (st) {
        case EEPFS_ERR_BAD_NAME: console_puts_p(PSTR("Err: name 1..6 chars\n")); break;
        case EEPFS_ERR_NO_SLOT:  console_puts_p(PSTR("Err: max 8 files\n")); break;
        case EEPFS_ERR_NOT_FOUND:console_puts_p(PSTR("File not found\n")); break;
        case EEPFS_ERR_EXISTS:   console_puts_p(PSTR("Target exists\n")); break;
        default:                 console_puts_p(PSTR("Err: EEPROM full\n")); break;
    }
}

static void cmd_ls(void) {
    console_lock();
    console_puts_p(PSTR("SLOT  NAME    LEN   OFF  CRC\n"));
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
            put_spaces(2);
            put_hex_u8(e.crc8);
            console_puts_p(eepfs_verify_entry(&e) ? PSTR(" OK\n") : PSTR(" BAD\n"));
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
    if (!eepfs_verify_entry(&e)) {
        console_puts_p(PSTR("[WARN: CRC-8 mismatch!]\n"));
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

static uint16_t compact_args_in_linebuf(uint8_t start_idx, uint8_t argc, char **argv) {
    uint16_t len = 0;
    for (uint8_t i = start_idx; i < argc; i++) {
        if (i > start_idx && len < SHELL_LINE_MAX) {
            line_buf[len++] = ' ';
        }
        const char *w = argv[i];
        while (*w != '\0' && len < SHELL_LINE_MAX) {
            line_buf[len++] = *w++;
        }
    }
    return len;
}

static void cmd_write_or_append(uint8_t argc, char **argv, bool is_append) {
    if (argc < 2) {
        console_puts_p(is_append ? PSTR("Usage: append <name> [text...]\n")
                                 : PSTR("Usage: write <name> [text...]\n"));
        return;
    }

    char fname[EEPFS_NAME_LEN + 2U];
    uint8_t fn_len = 0;
    while (fn_len < (sizeof(fname) - 1U) && argv[1][fn_len] != '\0') {
        fname[fn_len] = argv[1][fn_len];
        fn_len++;
    }
    fname[fn_len] = '\0';

    uint16_t len = compact_args_in_linebuf(2, argc, argv);
    eepfs_status_t st = is_append
        ? eepfs_append(fname, (const uint8_t *)line_buf, len)
        : eepfs_write(fname, (const uint8_t *)line_buf, len);

    if (st == EEPFS_OK) {
        console_lock();
        console_puts_p(is_append ? PSTR("Appended ") : PSTR("Saved "));
        console_put_u32(len);
        console_puts_p(PSTR(" B\n"));
        console_unlock();
    } else {
        print_eepfs_err(st);
    }
}

static void cmd_mv(uint8_t argc, char **argv) {
    if (argc < 3) {
        console_puts_p(PSTR("Usage: mv <old> <new>\n"));
        return;
    }
    eepfs_status_t st = eepfs_mv(argv[1], argv[2]);
    if (st == EEPFS_OK) {
        console_puts_p(PSTR("Renamed\n"));
    } else {
        print_eepfs_err(st);
    }
}

static void __attribute__((noinline)) cmd_hexdump(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: hexdump <name>\n"));
        return;
    }
    eepfs_entry_t e;
    if (!eepfs_find(argv[1], NULL, &e)) {
        console_puts_p(PSTR("File not found\n"));
        return;
    }

    uint8_t row[16];
    uint16_t pos = 0;
    console_lock();
    while (pos < e.length) {
        uint16_t n = eepfs_read_chunk(&e, pos, row, sizeof(row));
        if (n == 0) {
            break;
        }
        put_hex_u16(pos);
        console_puts_p(PSTR(": "));
        for (uint16_t i = 0; i < 16U; i++) {
            if (i < n) {
                put_hex_u8(row[i]);
            } else {
                put_spaces(2);
            }
            console_putc(' ');
        }
        console_putc('|');
        for (uint16_t i = 0; i < n; i++) {
            uint8_t b = row[i];
            console_putc((b >= 0x20U && b < 0x7FU) ? (char)b : '.');
        }
        console_puts_p(PSTR("|\n"));
        pos = (uint16_t)(pos + n);
    }
    console_unlock();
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

static void cmd_gpio(uint8_t argc, char **argv) {
    if (argc < 3) {
        console_puts_p(PSTR("Usage: gpio <D2..D13|A0..A5> <in|pullup|out|0|1|read>\n"));
        return;
    }
    uint8_t pin = 0;
    if (!hw_parse_pin(argv[1], &pin)) {
        console_puts_p(PSTR("Invalid/UART-reserved pin\n"));
        return;
    }

    if (strcmp_P(argv[2], PSTR("in")) == 0) {
        hw_gpio_mode(pin, HW_GPIO_IN);
    } else if (strcmp_P(argv[2], PSTR("pullup")) == 0) {
        hw_gpio_mode(pin, HW_GPIO_PULLUP);
    } else if (strcmp_P(argv[2], PSTR("out")) == 0) {
        hw_gpio_mode(pin, HW_GPIO_OUT);
    } else if (strcmp_P(argv[2], PSTR("1")) == 0) {
        hw_gpio_write(pin, 1);
    } else if (strcmp_P(argv[2], PSTR("0")) == 0) {
        hw_gpio_write(pin, 0);
    } else if (strcmp_P(argv[2], PSTR("read")) == 0) {
        int8_t v = hw_gpio_read(pin);
        console_lock();
        console_puts_p(PSTR("Pin="));
        console_put_u32((uint32_t)v);
        console_puts_p(PSTR("\n"));
        console_unlock();
        return;
    } else {
        console_puts_p(PSTR("Unknown gpio op\n"));
        return;
    }
    console_puts_p(PSTR("OK\n"));
}

static void cmd_adc(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: adc <0..5>\n"));
        return;
    }
    uint8_t ch = 0;
    if (!parse_u8(argv[1], &ch) || ch > 5U) {
        console_puts_p(PSTR("Channel must be 0..5\n"));
        return;
    }
    uint16_t raw = hw_adc_read(ch);
    uint32_t mv = ((uint32_t)raw * 5000UL) / 1023UL;

    console_lock();
    console_puts_p(PSTR("ADC"));
    console_put_u32(ch);
    console_puts_p(PSTR(": "));
    console_put_u32(raw);
    console_puts_p(PSTR("/1023 ("));
    console_put_u32(mv);
    console_puts_p(PSTR(" mV)\n"));
    console_unlock();
}

static void cmd_pwm(uint8_t argc, char **argv) {
    if (argc < 3) {
        console_puts_p(PSTR("Usage: pwm <3|5|6|11> <0..255>\n"));
        return;
    }
    uint8_t pin = 0, duty = 0;
    if (!hw_parse_pin(argv[1], &pin) || !parse_u8(argv[2], &duty) || !hw_pwm_set(pin, duty)) {
        console_puts_p(PSTR("PWM pins: 3, 5, 6, 11 (duty 0..255)\n"));
        return;
    }
    console_puts_p(PSTR("OK\n"));
}

static void cmd_vm(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: vm <forth-style code...>\n"));
        return;
    }
    uint16_t len = compact_args_in_linebuf(1, argc, argv);
    line_buf[len] = '\0';
    vm_run_inline(line_buf, true);
    console_puts_p(PSTR("\n"));
}

static void cmd_run(uint8_t argc, char **argv) {
    if (argc < 2) {
        console_puts_p(PSTR("Usage: run <file> [bg]\n"));
        return;
    }
    if (argc >= 3 && strcmp_P(argv[2], PSTR("bg")) == 0) {
        console_puts_p(app_vm_start(argv[1]) ? PSTR("VM background task started\n")
                                             : PSTR("VM busy or script not found\n"));
        return;
    }
    vm_run_file(argv[1], true);
    console_puts_p(PSTR("\n"));
}

static void __attribute__((noinline)) shell_dispatch(uint8_t argc, char **argv) {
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
    } else if (strcmp_P(argv[0], PSTR("top")) == 0) {
        cmd_top();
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
        cmd_write_or_append(argc, argv, false);
    } else if (strcmp_P(argv[0], PSTR("append")) == 0) {
        cmd_write_or_append(argc, argv, true);
    } else if (strcmp_P(argv[0], PSTR("mv")) == 0) {
        cmd_mv(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("hexdump")) == 0) {
        cmd_hexdump(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("rm")) == 0) {
        cmd_rm(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("format")) == 0) {
        eepfs_format();
        console_puts_p(PSTR("EEPROM formatted\n"));
    } else if (strcmp_P(argv[0], PSTR("gpio")) == 0) {
        cmd_gpio(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("adc")) == 0) {
        cmd_adc(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("pwm")) == 0) {
        cmd_pwm(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("vm")) == 0) {
        cmd_vm(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("run")) == 0) {
        cmd_run(argc, argv);
    } else if (strcmp_P(argv[0], PSTR("clear")) == 0) {
        console_clear();
    } else if (strcmp_P(argv[0], PSTR("reboot")) == 0) {
        console_puts_p(PSTR("Rebooting...\n"));
        task_sleep(20);
        kernel_reboot();
    } else {
        console_lock();
        console_puts_p(PSTR("Unknown: "));
        console_puts(argv[0]);
        console_puts_p(PSTR(" (try 'help')\n"));
        console_unlock();
    }
}

static void history_push(const char *cmd) {
    if (cmd[0] == '\0') {
        return;
    }
    if (hist_count > 0U) {
        uint8_t last = (uint8_t)((hist_head + SHELL_HIST_CAP - 1U) % SHELL_HIST_CAP);
        if (strcmp(hist_buf[last], cmd) == 0) {
            return; // Avoid consecutive duplicates
        }
    }
    strncpy(hist_buf[hist_head], cmd, SHELL_LINE_MAX - 1U);
    hist_buf[hist_head][SHELL_LINE_MAX - 1U] = '\0';
    hist_head = (uint8_t)((hist_head + 1U) % SHELL_HIST_CAP);
    if (hist_count < SHELL_HIST_CAP) {
        hist_count++;
    }
}

static void replace_line_text(uint8_t *line_len, const char *new_text) {
    console_lock();
    while (*line_len > 0U) {
        console_puts_p(PSTR("\b \b"));
        (*line_len)--;
    }
    uint8_t n = 0;
    while (n < (SHELL_LINE_MAX - 1U) && new_text[n] != '\0') {
        line_buf[n] = new_text[n];
        console_putc(new_text[n]);
        n++;
    }
    line_buf[n] = '\0';
    *line_len = n;
    cur_line_len = n;
    console_unlock();
}

static void __attribute__((noinline)) handle_tab_complete(uint8_t *line_len) {
    line_buf[*line_len] = '\0';

    // Determine whether user is completing command name or second-token filename
    const char *space = strchr(line_buf, ' ');
    if (space == NULL) {
        // Complete command name from PROGMEM
        uint8_t matches = 0;
        uint8_t common_len = 0;
        char first_match[12];
        first_match[0] = '\0';

        for (uint8_t i = 0; i < SHELL_CMD_COUNT; i++) {
            PGM_P cmd_p = (PGM_P)pgm_read_word(&shell_cmd_names[i]);
            if (strncmp_P(line_buf, cmd_p, *line_len) == 0) {
                char buf[12];
                strncpy_P(buf, cmd_p, sizeof(buf) - 1U);
                buf[sizeof(buf) - 1U] = '\0';
                if (matches == 0U) {
                    strcpy(first_match, buf);
                    common_len = (uint8_t)strlen(first_match);
                } else {
                    uint8_t k = 0;
                    while (k < common_len && buf[k] == first_match[k]) {
                        k++;
                    }
                    common_len = k;
                }
                matches++;
            }
        }

        if (matches == 1U) {
            uint8_t flen = (uint8_t)strlen(first_match);
            console_lock();
            for (uint8_t i = *line_len; i < flen && *line_len < (SHELL_LINE_MAX - 2U); i++) {
                line_buf[(*line_len)++] = first_match[i];
                console_putc(first_match[i]);
            }
            if (*line_len < (SHELL_LINE_MAX - 1U)) {
                line_buf[(*line_len)++] = ' ';
                console_putc(' ');
            }
            line_buf[*line_len] = '\0';
            cur_line_len = *line_len;
            console_unlock();
        } else if (matches > 1U) {
            if (common_len > *line_len) {
                console_lock();
                for (uint8_t i = *line_len; i < common_len && *line_len < (SHELL_LINE_MAX - 1U); i++) {
                    line_buf[(*line_len)++] = first_match[i];
                    console_putc(first_match[i]);
                }
                line_buf[*line_len] = '\0';
                cur_line_len = *line_len;
                console_unlock();
            } else {
                console_lock();
                console_puts_p(PSTR("\n"));
                for (uint8_t i = 0; i < SHELL_CMD_COUNT; i++) {
                    PGM_P cmd_p = (PGM_P)pgm_read_word(&shell_cmd_names[i]);
                    if (strncmp_P(line_buf, cmd_p, *line_len) == 0) {
                        console_puts_p(cmd_p);
                        console_putc(' ');
                    }
                }
                console_puts_p(PSTR("\n"));
                shell_redraw_prompt();
                console_unlock();
            }
        }
        return;
    }

    // Complete EEPROM filename for second argument
    const char *prefix = space + 1;
    while (*prefix == ' ') {
        prefix++;
    }
    if (strchr(prefix, ' ') != NULL) {
        return;
    }
    uint8_t plen = (uint8_t)strlen(prefix);
    eepfs_entry_t e;
    uint8_t matches = 0;
    char matched[EEPFS_NAME_LEN + 1U];
    matched[0] = '\0';

    for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
        if (eepfs_read_slot(s, &e)) {
            char fname[EEPFS_NAME_LEN + 1U];
            uint8_t n = 0;
            while (n < EEPFS_NAME_LEN && e.name[n] != '\0') {
                fname[n] = e.name[n];
                n++;
            }
            fname[n] = '\0';
            if (strncmp(fname, prefix, plen) == 0) {
                strcpy(matched, fname);
                matches++;
            }
        }
    }

    if (matches == 1U) {
        uint8_t mlen = (uint8_t)strlen(matched);
        console_lock();
        for (uint8_t i = plen; i < mlen && *line_len < (SHELL_LINE_MAX - 1U); i++) {
            line_buf[(*line_len)++] = matched[i];
            console_putc(matched[i]);
        }
        line_buf[*line_len] = '\0';
        cur_line_len = *line_len;
        console_unlock();
    } else if (matches > 1U) {
        console_lock();
        console_puts_p(PSTR("\n"));
        for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
            if (eepfs_read_slot(s, &e)) {
                char fname[EEPFS_NAME_LEN + 1U];
                uint8_t n = 0;
                while (n < EEPFS_NAME_LEN && e.name[n] != '\0') {
                    fname[n] = e.name[n];
                    n++;
                }
                fname[n] = '\0';
                if (strncmp(fname, prefix, plen) == 0) {
                    console_puts(fname);
                    console_putc(' ');
                }
            }
        }
        console_puts_p(PSTR("\n"));
        shell_redraw_prompt();
        console_unlock();
    }
}

static void print_banner_and_prompt(void) {
    console_clear();
    console_puts_p(PSTR(
        "========================================\n"
        "  ArduMini OS v2.0 (ATmega328P)\n"
        "  Preemptive | Semaphores | Slab | VM\n"
        "========================================\n"
        "Type 'help' for commands.\n\n"
    ));
    shell_at_prompt = true;
    console_puts_p(PSTR("ardumini> "));
}

void shell_task(void) {
    print_banner_and_prompt();

    uint8_t line_len = 0;
    char prev_rx = 0;
    uint8_t esc_state = 0;
    uint8_t hist_pos = 0; // 0 = editing fresh line, 1..hist_count = browsing history

    for (;;) {
        // Block cleanly on rx_sem until PuTTY sends a byte (0% polling CPU)
        char c = console_getc();

        do {
            if (esc_state == 1U) {
                esc_state = (c == '[') ? 2U : 0U;
                prev_rx = c;
                continue;
            }
            if (esc_state == 2U) {
                esc_state = 0U;
                if (c == 'A' && hist_pos < hist_count) {
                    hist_pos++;
                    uint8_t idx = (uint8_t)((hist_head + SHELL_HIST_CAP - hist_pos) % SHELL_HIST_CAP);
                    replace_line_text(&line_len, hist_buf[idx]);
                } else if (c == 'B' && hist_pos > 0U) {
                    hist_pos--;
                    if (hist_pos == 0U) {
                        replace_line_text(&line_len, "");
                    } else {
                        uint8_t idx = (uint8_t)((hist_head + SHELL_HIST_CAP - hist_pos) % SHELL_HIST_CAP);
                        replace_line_text(&line_len, hist_buf[idx]);
                    }
                }
                prev_rx = c;
                continue;
            }

            if (c == 0x1B) { // ESC prefix for ANSI arrow keys
                esc_state = 1U;
            } else if (c == '\t') {
                handle_tab_complete(&line_len);
            } else if (c == '\r' || c == '\n') {
                if (c == '\n' && prev_rx == '\r') {
                    prev_rx = c;
                    continue;
                }
                shell_at_prompt = false;
                console_puts_p(PSTR("\n"));
                line_buf[line_len] = '\0';
                history_push(line_buf);
                hist_pos = 0U;

                uint8_t argc = shell_tokenize(line_buf, argv_buf, SHELL_MAX_ARGS);
                shell_dispatch(argc, argv_buf);

                line_len = 0U;
                cur_line_len = 0U;
                line_buf[0] = '\0';
                shell_at_prompt = true;
                console_puts_p(PSTR("ardumini> "));
            } else if (c == '\b' || c == 0x7F) {
                if (line_len > 0U) {
                    line_len--;
                    cur_line_len = line_len;
                    line_buf[line_len] = '\0';
                    console_puts_p(PSTR("\b \b"));
                }
            } else if (c == 0x0C) { // Ctrl+L
                console_clear();
                line_buf[line_len] = '\0';
                shell_redraw_prompt();
            } else if (c >= 0x20 && c < 0x7F) {
                if (line_len < (SHELL_LINE_MAX - 1U)) {
                    line_buf[line_len++] = c;
                    cur_line_len = line_len;
                    line_buf[line_len] = '\0';
                    console_lock();
                    console_putc(c);
                    console_unlock();
                }
            }
            prev_rx = c;
        } while (console_try_getc(&c));
    }
}
