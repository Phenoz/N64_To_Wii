# Rugrats: Scavenger Hunt -> Wii (native) build. Work in progress (NOTES.md).
# The decomp has no licence; its author allowed this use (NOTES.md).
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../rugrats-decomp (the decomp's checkout) and the user's ROM. The decomp
# itself need not be built: it has no linked ELF; addresses come from its
# configuration (gen_syms.py): its data units name every variable by its
# address (D_8XXXXXXX).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/rugrats-decomp
ROM     ?= $(ROOT)/Rugrats - Scavenger Hunt (USA).z64
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := rugrats-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80000400-0x80400000, the program's code, data, BSS and the
# RAM above it the game uses) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

N64_DEFS := -D_LANGUAGE_C -DTARGET_N64 -DTARGET_WII -DF3DEX_GBI -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DNDEBUG -D_FINALROM
N64_INCS := -I$(DECOMP)/src -I$(DECOMP)/src/libmus -I$(DECOMP)/src/libultra -I$(ULTRALIB)/include \
            -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc
# gnu89: the decomp is GCC 2.7 C (implicit int, old-style definitions).
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size, which GCC would take to bound the loops over them
# (Global Assault's lights, wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu89 -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w -fsigned-char \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_J \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C unit the decomp's unit lists name (config/us), less the
# src/runtime units the runtime replaces (libultra-replaced.txt: this decomp
# keeps much of libultra there under descriptive names). Of src/libultra only
# the gu maths: the runtime replaces the OS, the synthesizer (n_audio:
# audio_naudio.c) and the pak code (the game only asks osPfsIsPlug). libmus,
# the music driver, is built.
REPLACED := $(shell awk '!/^\#/ && NF {print $$NF}' libultra-replaced.txt)
UNITS := $(shell cat $(DECOMP)/config/us/*_units.tsv | awk -F'\t' '!/^\#/ && $$3 ~ /\.c$$/ {print $$3}' | LC_ALL=C sort -u)
GAME_SRCS := $(filter-out $(REPLACED) src/libultra/%,$(UNITS)) $(filter src/libultra/gu_%,$(UNITS))
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

# Floats the decomp passes as integer bits, as MIPS o32 allows, where a
# declaration disagrees with the definition: wii/bt2/gen_float_wrappers.py
# --extra makes a wrapper per call, -D<function>=<wrapper> for the files that
# make such calls (static_checks.py param-type). The Elmo decomps' other two
# tools, cast_calls.py and sp_frame.py, find nothing here: no calls through
# casts, no spXX stack locals.
-include $(BUILD)/wrappers.mk
$(shell sed -n 's/: WRAPDEFS.*//p' $(BUILD)/wrappers.mk 2>/dev/null | LC_ALL=C sort -u): $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: ../bt2/gen_float_wrappers.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	cd $(DECOMP) && python3 $(CURDIR)/../bt2/gen_float_wrappers.py --extra $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w $(N64_INCS) $(N64_DEFS) -- $(GAME_SRCS)
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/rugrats_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"rugrats"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The main loop's step count: the test clock (game.conf).
TICK_ADDR := 0x80099B30
RT_DEFS := -DN64RT_GAME_ENTRY=rugrats_entry -DN64RT_AUDIO_CLASSIC -DN64RT_FX_CHUNK=184 -DN64RT_VI_SIZE -DN64RT_VI_SIZE_LIVE $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/rugrats
	@cp $(TARGET).dol dist/n64wii/rugrats/boot.dol
	@printf "Put your own Rugrats: Scavenger Hunt (USA) ROM here, named rugrats.z64 (big-endian .z64).\n" > dist/n64wii/rugrats/README.txt
	@$(PUT_META) dist/n64wii/rugrats/meta.xml
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses (the code
# segment's data and the BSS); the program goes above.
N64_FIXED_RANGES := 80003400-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

# Two links: the first finds which N64 functions exist on the Wii (for the
# trampoline table), the second has the table.
$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o rugrats.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o rugrats.ld $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/syms.ld $(BUILD)/n64_syms.txt $(BUILD)/tramp.c &: $(OBJS) gen_syms.py libultra-replaced.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	$(NM) -A -g --defined-only $(GAME_OBJS) > $(BUILD)/unit_syms.txt
	python3 gen_syms.py $(DECOMP)/analysis/survey/functions.toml libultra-replaced.txt \
	  $(BUILD)/undefined.txt $(BUILD)/defined.txt $(BUILD)/unit_syms.txt $(DECOMP) \
	  $(BUILD)/n64_syms.txt $(BUILD)/syms.ld $(BUILD)/tramp.c

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
$(BUILD)/tramp.o: $(BUILD)/tramp.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

include ../narrow.mk

# Each file goes through unpin.py first (MIPS register pins and empty asm
# barriers, NOTES.md).
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/unpin.py ../tools/shift_count.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@python3 ../tools/unpin.py $< $(BUILD)/game/$*.unpinned.c
	@$(NARROW) $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/shift_count.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(CC) $(N64_CFLAGS) $(WRAPDEFS) $(if $(STACKCHECK),-fstack-protector-all) -I$(dir $<) -fdata-sections -mno-sdata \
	  -c $(BUILD)/game/$*.unpinned.c -o $(abspath $@)

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/rugrats_stubs.o: rugrats_stubs.c $(RT)/plat.h $(RT)/gsm_decode.h $(RT)/speech_mix.h
	@mkdir -p $(dir $@)
	@echo CC rugrats_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
