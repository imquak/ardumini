MCU        := atmega328p # Microcontroller
PART       := m328p
F_CPU      := 16000000UL # Clock speed
PORT       := COM3 # Serial port
BAUD       := 115200 # Serial speed for flashing
PROGRAMMER := arduino
OPT        := -Oz # Optimizations
TARGET     := main

CC         := avr-gcc # Compiler
OBJCOPY    := avr-objcopy # Object file conversion
SIZE       := avr-size # Size of the binary
AVRDUDE    := avrdude # Flashing tool

CFLAGS     := -mmcu=$(MCU) -DF_CPU=$(F_CPU) $(OPT) -Wall -Wextra -std=gnu11

SRCS       := $(TARGET).c
ELF        := $(TARGET).elf
HEX        := $(TARGET).hex # Ideal for flashing 

.PHONY: all build size flash clean 

all: build size

build: $(HEX)

$(ELF): $(SRCS) # Normal compilation to ELF format
	$(CC) $(CFLAGS) $< -o $@

$(HEX): $(ELF) # Convert ELF to HEX format for flashing (and remove EEPROM section)
	$(OBJCOPY) -O ihex -R .eeprom $< $@ 

size: $(ELF)
	$(SIZE) -C --mcu=$(MCU) $< || $(SIZE) $<

flash: $(HEX)
	$(AVRDUDE) -p $(PART) -c $(PROGRAMMER) -P $(PORT) -b $(BAUD) -U flash:w:$<:i

clean:
	rm -f $(ELF) $(HEX)