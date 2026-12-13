MCU        := atmega328p
PART       := m328p
F_CPU      := 16000000UL
PORT       := COM3
BAUD       := 115200
PROGRAMMER := arduino
OPT        := -Os
TARGET     := main

CC         := avr-gcc
OBJCOPY    := avr-objcopy
SIZE       := avr-size
AVRDUDE    := avrdude

CFLAGS     := -mmcu=$(MCU) -DF_CPU=$(F_CPU) $(OPT) -Wall -Wextra -std=gnu11 -MMD -MP

SRCS       := main.c uart.c console.c timer.c kernel.c slab.c eeprom_fs.c hw.c vm.c shell.c
OBJS       := $(SRCS:.c=.o)
DEPS       := $(SRCS:.c=.d)
ELF        := $(TARGET).elf
HEX        := $(TARGET).hex

.PHONY: all build size flash clean

all: build size

build: $(HEX)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

$(ELF): $(OBJS)
	$(CC) $(CFLAGS) $(OBJS) -o $@

$(HEX): $(ELF)
	$(OBJCOPY) -O ihex -R .eeprom $< $@

size: $(ELF)
	$(SIZE) $<

flash: $(HEX)
	$(AVRDUDE) -p $(PART) -c $(PROGRAMMER) -P $(PORT) -b $(BAUD) -U flash:w:$<:i

clean:
	cmd /c del /f /q *.o *.d *.su $(ELF) $(HEX) 2>nul || exit 0

-include $(DEPS)
