# Donald Duck: Goin' Quackers -> Wii (native) build. Work in progress (NOTES.md).
#
#   source ../../toolchain/env.sh && make
#
# Needs ../../ddgq-decomp with its CPU build done once
# (python3 matching/build.py setup, then cpu: no ROM needed): its ELF gives
# every name's N64 address.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/ddgq-decomp
N64_ELF := $(DECOMP)/build/matching/cpu/program.elf
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := ddgq-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)
# What is made from the list of linked objects, which differ between the
# release and the test build.
LNK     := $(BUILD)/link$(VARIANT)
$(shell mkdir -p $(LNK))

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# 8 MB, an Expansion Pak (the game's high resolution): the Wii program sits
# above the N64 RAM.
LINK_BASE := 0x80800000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

N64_DEFS := -DTARGET_WII
N64_INCS := -I$(DECOMP)/matching/include
# GCC 2.7.2's C: plain char is signed on MIPS.
# -fno-delete-null-pointer-checks: the link sets gProgramCompressed at address
# 0 for "no", and GCC takes a symbol's address for never 0.
N64_BASE := -g -O2 -std=gnu89 -fsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations \
            -fno-common -fwrapv -fno-delete-null-pointer-checks -w \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS) -include $(CURDIR)/os_names.h
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_K \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code and data: every C file of the decomp but its copies of libultra
# and libaudio's synthesizer, which are the runtime's (os_names.h). The
# Controller Pak's file system (os_pfs) stays the game's. Also left out: the
# display lists of segment 1 (the game reads them from the ROM; ddgq.ld), a
# function nothing calls that only kept libraries linked, and libgcc's.
GAME_DROP := matching/data/initial_lists.c matching/src/startup/retain_boot_libraries.c \
             matching/src/audio_manager/audio_get_effect.c matching/src/audio_manager/audio_set_effect_param.c
GAME_SRCS := $(filter-out $(GAME_DROP),$(shell cd $(DECOMP) && find matching/src matching/data -name '*.c' \
               -not -path '*/src/os_[a-oq-z]*/*' -not -path '*/src/os_pi/*' -not -path '*/src/os_pak/*' \
               -not -path '*/src/audio_synth/*' -not -path '*/src/audio_filter/*' -not -path '*/src/audio_reverb/*' \
               -not -path '*/src/audio_heap/*' -not -path '*/src/audio_list/*' | LC_ALL=C sort)) \
             matching/src/audio_filter/audio_copy_bytes.c
GAME_OBJS := $(GAME_SRCS:matching/%.c=$(BUILD)/game/%.o)
# The variables are all in matching/data (matching/src defines functions only).
DATA_OBJS := $(filter $(BUILD)/game/data/%,$(GAME_OBJS))

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt$(VARIANT)/ddgq_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"ddgq"' -DN64RT_RAM_SIZE=0x800000 -DN64RT_PADS_EVERY_RETRACE $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# gGameClock.frame, one per game step (game.conf).
TICK_ADDR := 0x800E1BBC
# The game's microcode does no near clipping (F3DEX.NoN).
# N64RT_CPU_FRAMES: notices, menus and the loading screen are painted by the
# processor (ddgq_stubs.c, ddgq_painted).
RT_DEFS := -DN64RT_GAME_ENTRY=ddgq_entry -DN64RT_CPU_FRAMES -DN64RT_GAME_FX -DN64RT_UCODE_NON -DN64RT_AUDIO_CLASSIC -DN64RT_RAM_SIZE=0x800000 \
           $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/ddgq
	@cp $(TARGET).dol dist/n64wii/ddgq/boot.dol
	@printf "Put your own Donald Duck: Goin' Quackers (USA) ROM here, named ddgq.z64 (big-endian .z64).\n" > dist/n64wii/ddgq/README.txt
	@cp package/meta.xml dist/n64wii/ddgq/
	@echo packaged dist/

N64_FIXED_RANGES := 80004000-80800000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

$(TARGET).elf: $(OBJS) $(LNK)/n64_syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/ddgq_data.o ddgq.ld
	$(CC) $(LDFLAGS) @$(LNK)/objects.txt $(BUILD)/layout.o $(BUILD)/ddgq_data.o $(LNK)/n64_syms.ld ddgq.ld \
	  -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/n64_syms.txt: $(N64_ELF)
	@mkdir -p $(BUILD)
	mips-linux-gnu-readelf -s -W $< > $@

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(DATA_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(DATA_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/ddgq_data.c: gen_data.py $(BUILD)/layout.ld
	python3 gen_data.py $(BUILD)/layout.ld > $@

$(BUILD)/layout.o $(BUILD)/ddgq_data.o: $(BUILD)/%.o: $(BUILD)/%.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

# 3,000 objects: too many for a command line.
$(LNK)/n64_syms.ld: $(OBJS) $(BUILD)/n64_syms.txt $(ROOT)/wii/gga/gen_n64_syms.py
	@mkdir -p $(LNK)
	$(file >$(LNK)/objects.txt,$(OBJS))
	@$(NM) -u @$(LNK)/objects.txt | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(LNK)/undefined.txt
	@$(NM) -g --defined-only @$(LNK)/objects.txt | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(LNK)/defined.txt
	python3 $(ROOT)/wii/gga/gen_n64_syms.py $(BUILD)/n64_syms.txt $(LNK)/undefined.txt $(LNK)/defined.txt | \
	  grep -vE 'PROVIDE\((gTvType|gInstalledMemory|gCartBase|gResetType|gNmiBuffer|gSegmentOneList) ' > $@

# No narrow_calls.py here: the decomp declares every function once, in a header
# its definition includes too (-Wmissing-prototypes, -Wimplicit-function-
# declaration and -Wincompatible-pointer-types find nothing; NOTES.md), so no
# call can disagree with its function.

# (shift_count.py: shift counts past 31, as MIPS reads them; most files shift
# nothing, and starting Python 3,000 times took half the build)
# These write the cache back for the RSP, not to show a painted picture.
$(BUILD)/game/src/graphics/%.o $(BUILD)/game/src/audio_manager/%.o: N64_CFLAGS += -DDDGQ_NO_PAINT
$(BUILD)/game/%.o: $(DECOMP)/matching/%.c ../tools/shift_count.py os_names.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$(DECOMP)/matching/$*.c"'; \
	  if grep -qE '<<|>>' matching/$*.c; then python3 $(abspath ../tools/shift_count.py) matching/$*.c -; else cat matching/$*.c; fi; } | \
	  $(CC) $(N64_CFLAGS) $(GAME_DEBUG) -I$(DECOMP)/matching/$(dir $*) -MMD -MF $(abspath $(BUILD))/game/$*.d -MT $@ \
	  -fdata-sections -mno-sdata -x c -c - -o $(abspath $@)

$(BUILD)/rt$(VARIANT)/ddgq_stubs.o: ddgq_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC ddgq_stubs.c
	@$(CC) $(RT_CFLAGS) $(WII_EXTRA) $(RT_EXTRA) -Wall -I$(RT) -c $< -o $@

$(filter-out %/ddgq_stubs.o,$(RT_OBJS)): $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
-include $(GAME_OBJS:%.o=%.d)
$(RT_OBJS) $(WII_OBJS): Makefile
