# ardumini

A bare-metal, preemptive multitasking OS for the Arduino Uno (ATmega328P) written in C and AVR inline assembly without the Arduino core.

It runs inside 2 KB of SRAM and ~21 KB of Flash, accessed over USB serial using PuTTY.

## Features

- **Preemptive kernel**: 1 ms Timer1 CTC tick, naked assembly context switcher (`r0`-`r31`, `SREG`, `SPL`/`SPH`), priority + round-robin scheduling, non-blocking `task_sleep()`, and a `SLEEP_MODE_IDLE` idle task.
- **Synchronization & memory**: Blocking binary mutexes, counting semaphores, an `O(1)` 16x16-byte slab allocator, and runtime stack-canary (`0xAA`) overflow checks with watchdog reset.
- **Interrupt-driven UART**: 64-byte RX/TX ring buffers with semaphore-based blocking I/O and RX drop tracking at 115200 baud (`8N1`).
- **Interactive shell**: Command history (`Up`/`Down`), `Tab` autocomplete for commands and filenames, `Ctrl+L` clear, live `top` monitor, `ps`, `mem`, and `uptime`.
- **1 KB EEPROM filesystem**: Up to 8 files (6-char names) with CRC-8 verification, `write`, `append`, `cat`, `mv`, `hexdump`, `rm` (with compaction), and `format`.
- **Hardware tools**: `gpio`, 10-bit `adc`, and `pwm` (Timer0/Timer2) commands. Pins `D0`/`D1` are protected to keep serial working.
- **Stack script VM**: Forth-style interpreter (`vm` / `run`) that runs inline or from EEPROM scripts in the foreground or background (`bg`), using slab memory for its stack, variables (`V0`-`V7`), and loops.

## Requirements

- Arduino Uno (ATmega328P @ 16 MHz)
- `avr-gcc`, `avr-objcopy`, `avr-size`, `avrdude`, and `make`
- PuTTY (or any serial terminal)

## Build & Flash

Check `PORT` in `Makefile` (defaults to `COM3`), then build and flash:

```sh
make
make flash
```

Make sure PuTTY is closed before running `make flash` so `COM3` isn't locked.

## Connecting with PuTTY

- **Connection type**: Serial
- **Serial line**: `COM3` (or your board's port)
- **Speed**: `115200`
- **Data bits / Stop bits / Parity**: `8 / 1 / None`
- **Flow control**: `None`

Opening the port resets the board via DTR and prints the boot prompt (`ardumini> `).

## Quick Usage

```text
help                          list commands
ps                            show tasks, states, priority, and CPU ticks
mem                           show SRAM usage, slab blocks, and stack high-water marks
top                           live system monitor (press any key to exit)
led <on|off|blink>            control Pin 13 LED
demo <on|off>                 toggle background CPU + mutex test task
```

### EEPROM Files

```text
write note hello              create/overwrite a file
append note _world            append to a file
cat note                      print file contents (verifies CRC-8)
hexdump note                  inspect raw bytes
mv note notes                 rename a file
ls                            list files and CRC status
rm notes                      delete and compact space
```

### Hardware & Scripting

```text
gpio 13 out                   set pin mode (in, pullup, out, 0, 1, read)
adc 0                         read A0 (0-1023 and mV)
pwm 5 128                     set PWM duty (pins 3, 5, 6, 11)

vm 6 7 * . CR                 run inline stack script (prints 42)
write blink 5 TIMES 1 LED 200 MS 0 LED 200 MS NEXT
run blink bg                  run saved script as a background task
```

Press `Ctrl+C` to stop a foreground script, or `kill <id>` for background tasks.
