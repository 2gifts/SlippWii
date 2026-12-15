# SlippWii Forwarder: build/forwarder.dol, which starts apps/SlippWii/boot.dol (source/main.c),
# with the booter (booter/) built into it. Needs DEVKITPRO and DEVKITPPC: tools/env.sh, or
# devkitPro's Docker image (README.md).
ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: source tools/env.sh)
endif

PREFIX	:= $(DEVKITPPC)/bin/powerpc-eabi-
CC	:= $(PREFIX)gcc
OBJCOPY	:= $(PREFIX)objcopy
OBJDUMP	:= $(PREFIX)objdump
BIN2S	:= $(DEVKITPRO)/tools/bin/bin2s
ELF2DOL	:= $(DEVKITPRO)/tools/bin/elf2dol
LIBOGC	:= $(DEVKITPRO)/libogc
BUILD	:= build

# The booter: no libogc, no small data (r13 is not set up), no calls to a memcpy.
BOOTER_FLAGS := -mcpu=750 -mno-eabi -mno-sdata -Os -ffreestanding -fno-tree-loop-distribute-patterns \
	-Wall -Wextra -nostdlib -nostartfiles -Wl,--no-warn-rwx-segments
MACHDEP	:= -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float
CFLAGS	:= -Os -Wall -Wextra $(MACHDEP) -I$(LIBOGC)/include
LIBS	:= -L$(LIBOGC)/lib/wii -lfat -logc

all: $(BUILD)/forwarder.dol

$(BUILD):
	mkdir -p $@

$(BUILD)/booter.elf: booter/link.ld booter/crt0.s booter/booter.c | $(BUILD)
	$(CC) $(BOOTER_FLAGS) -T $^ -o $@
	@# only code and constants: booter.bin is loaded as it is, nothing zeroes a BSS
	@if $(OBJDUMP) -h $@ | grep -E ' \.(s?data|s?bss|got)'; then echo "booter: has data or BSS" >&2; rm -f $@; exit 1; fi

$(BUILD)/booter.bin: $(BUILD)/booter.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/booter_bin.o: $(BUILD)/booter.bin
	$(BIN2S) -a 32 $< > $(BUILD)/booter_bin.s
	$(CC) -c -x assembler-with-cpp $(BUILD)/booter_bin.s -o $@

$(BUILD)/forwarder.elf: source/main.c $(BUILD)/booter_bin.o
	$(CC) $(CFLAGS) $^ $(LIBS) -o $@

$(BUILD)/forwarder.dol: $(BUILD)/forwarder.elf
	$(ELF2DOL) $< $@

clean:
	rm -rf $(BUILD)

.PHONY: all clean
