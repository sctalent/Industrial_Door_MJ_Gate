# MJ gate controller DS1 voltmeter - CH32V003A4M6 firmware
#
#   make            build build/*.elf and MJ_DS1_voltmeter.hex/.bin
#   make test       build and run the host unit test
#   make clean
#
# Needs riscv64-unknown-elf-gcc (Ubuntu noble gcc-riscv64-unknown-elf 13.2)
# on PATH, or set CROSS=/path/to/riscv64-unknown-elf-

CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
SIZE    := $(CROSS)size
HOSTCC  ?= gcc

NAME    := MJ_DS1_voltmeter
BUILD   := build
SRC     := src

ARCH    := -march=rv32ec_zicsr -mabi=ilp32e
CFLAGS  := $(ARCH) -Os -ffreestanding -nostdlib -Wall -Wextra -Werror \
           -ffunction-sections -fdata-sections -fno-common -g -std=c11
ASFLAGS := $(ARCH) -Wall -Wextra -Werror -g
# libgcc (rv32e/ilp32e multilib) supplies __mulsi3/__udivsi3/__umodsi3
LDFLAGS := $(ARCH) -nostdlib -nostartfiles -T $(SRC)/link.ld \
           -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(NAME).map -Wl,--print-memory-usage
LDLIBS  := -lgcc

OBJS := $(BUILD)/startup.o $(BUILD)/main.o $(BUILD)/voltmeter.o

all: $(NAME).hex $(NAME).bin $(BUILD)/$(NAME).lst
	$(SIZE) -A $(BUILD)/$(NAME).elf
	$(SIZE) $(BUILD)/$(NAME).elf

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: $(SRC)/%.c $(SRC)/ch32v003_regs.h $(SRC)/voltmeter.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: $(SRC)/%.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/$(NAME).elf: $(OBJS) $(SRC)/link.ld
	$(CC) $(LDFLAGS) $(OBJS) $(LDLIBS) -o $@

$(NAME).hex: $(BUILD)/$(NAME).elf
	$(OBJCOPY) -O ihex $< $@

$(NAME).bin: $(BUILD)/$(NAME).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/$(NAME).lst: $(BUILD)/$(NAME).elf
	$(OBJDUMP) -d -S $< > $@

test: $(BUILD)/host_test
	./$(BUILD)/host_test

$(BUILD)/host_test: test/host_test.c $(SRC)/voltmeter.c $(SRC)/voltmeter.h | $(BUILD)
	$(HOSTCC) -std=c99 -O2 -Wall -Wextra -Werror -I$(SRC) test/host_test.c $(SRC)/voltmeter.c -lm -o $@

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
