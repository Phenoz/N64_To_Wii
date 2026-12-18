# n64toWii launcher: one Homebrew Channel entry for all the game ports.
#
#   source ../../toolchain/env.sh && make            # n64wii.dol
#   make package                                     # dist/apps/n64wii
#   make TEST=1                                      # n64wii-test.elf: starts the first game by itself
#
# Linked at 0x81200000, above where any port loads (they stay below
# 0x81000000), so it can copy a port into memory and start it.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

RT      := ../n64rt
BUILD   := build
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float
ifeq ($(TEST),1)
VARIANT := -test
DEFS    := -DLAUNCHER_TEST
endif
TARGET  := n64wii$(VARIANT)
CFLAGS  := -g -O2 -Wall $(MACHDEP) $(DEFS) -I$(DEVKITPRO)/libogc/include -I$(RT)
LDFLAGS := -g $(MACHDEP) -Wl,--section-start,.init=0x81200000 -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm
OBJS    := $(BUILD)$(VARIANT)/main.o $(BUILD)$(VARIANT)/dolboot.o $(BUILD)$(VARIANT)/sdmount.o

.PHONY: all package clean
all: $(TARGET).dol

$(TARGET).dol: $(TARGET).elf
	elf2dol $< $@

$(TARGET).elf: $(OBJS)
	powerpc-eabi-gcc $(LDFLAGS) $(OBJS) $(LIBS) -o $@

$(BUILD)$(VARIANT)/main.o: main.c $(RT)/dolboot.h $(RT)/sdmount.h
	@mkdir -p $(dir $@)
	powerpc-eabi-gcc $(CFLAGS) -c $< -o $@

$(BUILD)$(VARIANT)/dolboot.o: $(RT)/dolboot.c $(RT)/dolboot.h
	@mkdir -p $(dir $@)
	powerpc-eabi-gcc $(CFLAGS) -c $< -o $@

$(BUILD)$(VARIANT)/sdmount.o: $(RT)/sdmount.c $(RT)/sdmount.h
	@mkdir -p $(dir $@)
	powerpc-eabi-gcc $(CFLAGS) -c $< -o $@

# SD card layout: copy dist/* to the card's root.
package: $(TARGET).dol
	@[ "$(TEST)" != 1 ] || { echo "package: use the normal build (without TEST=1)"; exit 1; }
	@mkdir -p dist/apps/n64wii
	@cp $(TARGET).dol dist/apps/n64wii/boot.dol
	@cp package/meta.xml package/icon.png dist/apps/n64wii/
	@echo packaged dist/

clean:
	rm -rf build build-test *.elf *.dol dist
