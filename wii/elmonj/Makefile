# Sesame Street: Elmo's Number Journey -> Wii (native) build. Work in
# progress (NOTES.md).
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../elmonj-decomp (the decomp's checkout) and the user's
# ROM. The decomp itself need not be built (its compilers are not here):
# addresses come from its symbols.ld and tools/flags.tsv (gen_syms.py), and
# the program's data from the ROM, at its N64 addresses (as Rugrats').
# Letter Adventure's Makefile (wii/elmola) with Number Journey's names and
# addresses; gen_syms.py and static_gu.py are shared from there.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/elmonj-decomp
ROM     ?= $(ROOT)/Sesame Street - Elmo's Number Journey (USA).z64
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := elmonj-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80000400-0x80400000, the program's code, data, BSS and the
# RAM above it the game uses) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The decomp's include paths (its tools/cc.sh): the library units and the
# game units below the first library address (0x8004DE70) see the SDK
# headers (GAME_SDK); the game units above see only include/.
SDK_INCS := -I$(DECOMP)/include/compiler/gcc -I$(DECOMP)/include/PR -I$(DECOMP)/include/libultra -I$(DECOMP)/include \
            -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DF3DEX_GBI -DNDEBUG
N64_DEFS := -DTARGET_N64 -DTARGET_WII
# gnu89: the decomp is GCC 2.7 C (implicit int, old-style definitions).
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size (wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu89 -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w -fsigned-char \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_J \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C unit of tools/flags.tsv, less libultra (the runtime has
# the OS, the synthesizer and the debugger; the gu maths is built) and the
# units libultra-replaced.txt lists (the synthesizer's internals in
# src/game and src/libmus, functions elmonj_stubs.c has), plus the units
# under src/libultra it marks 'keep' (the scheduler, sprites, a libmus
# function filed there).
REPLACED := $(shell awk '!/^\#/ && NF && $$2 != "keep" {print $$NF}' libultra-replaced.txt)
KEPT := $(shell awk '!/^\#/ && $$2 == "keep" {print $$NF}' libultra-replaced.txt)
UNITS := $(shell awk -F'\t' '!/^\#/ && $$1 ~ /^src\/.*\.c$$/ {print $$1}' $(DECOMP)/tools/flags.tsv)
GAME_SRCS := $(filter-out $(REPLACED) src/libultra/%,$(UNITS)) $(filter src/libultra/gu/%,$(UNITS)) $(KEPT)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

# Stack locals whose address is taken keep the N64's layout (../tools/
# sp_frame.py: the code reads a local's neighbours through its address).
# Floats the decomp passes as integer bits, as MIPS o32 allows: calls
# through a cast (../tools/cast_calls.py, rewritten in each file's copy)
# and declarations that disagree with the definition (wii/bt2/
# gen_float_wrappers.py: a wrapper per call, -D<function>=<wrapper> for
# the files that make such calls).
$(BUILD)/cast_index.tsv: ../tools/cast_calls.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	@cd $(DECOMP) && python3 $(CURDIR)/../tools/cast_calls.py index $(CURDIR)/$@ $(GAME_SRCS)
-include $(BUILD)/wrappers.mk
$(shell sed -n 's/: WRAPDEFS.*//p' $(BUILD)/wrappers.mk 2>/dev/null | LC_ALL=C sort -u): $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: ../bt2/gen_float_wrappers.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	cd $(DECOMP) && python3 $(CURDIR)/../bt2/gen_float_wrappers.py --extra $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w $(SDK_INCS) -DGAME_SDK -DGAME_NUMBER $(N64_DEFS) -- $(GAME_SRCS)
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/elmonj_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"elmonj"' -DN64RT_PADS_EVERY_RETRACE $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The main loop's step count: the test clock (game.conf).
TICK_ADDR := 0x80106C7C
RT_DEFS := -DN64RT_GAME_ENTRY=elmonj_entry -DN64RT_AUDIO_CLASSIC -DN64RT_FX_CHUNK=184 -DN64RT_VI_SIZE -DN64RT_CONT_EVENT_ONLY -DN64RT_EDGE_BLEND $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

# The decomp has libultra's sine and cosine under their long names only; the
# camera functions would get the C library's, whose results differ slightly.
LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -Wl,--defsym=sinf=__sinf,--defsym=cosf=__cosf -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/elmonj
	@cp $(TARGET).dol dist/n64wii/elmonj/boot.dol
	@printf "Put your own Sesame Street: Elmo's Number Journey (USA) ROM here, named elmonj.z64 (big-endian .z64).\n" > dist/n64wii/elmonj/README.txt
	@$(PUT_META) dist/n64wii/elmonj/meta.xml
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses (none: the
# game's data is the image's); the program goes above.
N64_FIXED_RANGES := 80003400-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

# Two links: the first finds which N64 functions exist on the Wii (for the
# trampoline table), the second has the table.
$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o elmonj.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o elmonj.ld $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/syms.ld $(BUILD)/n64_syms.txt $(BUILD)/tramp.c &: $(OBJS) ../elmola/gen_syms.py libultra-replaced.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	$(NM) -A -g --defined-only $(GAME_OBJS) > $(BUILD)/unit_syms.txt
	python3 ../elmola/gen_syms.py $(DECOMP) libultra-replaced.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt \
	  $(BUILD)/unit_syms.txt $(BUILD)/n64_syms.txt $(BUILD)/syms.ld $(BUILD)/tramp.c

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
$(BUILD)/tramp.o: $(BUILD)/tramp.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

# Each file goes through unpin.py first (MIPS register pins and empty asm
# barriers). Include paths per unit as the decomp's tools/cc.sh. Some gu
# units keep a static copy of a function libultra's headers declare
# (guScaleF in guScale's unit): renamed in that unit.
game_incs = $(if $(filter src/lib%,$(1)),$(SDK_INCS),$(if $(call below_lib,$(1)),$(SDK_INCS) -DGAME_SDK -DGAME_NUMBER,-I$(DECOMP)/include))
below_lib = $(shell a=$(1); a=$${a##*func_}; a=$${a%.c}; [[ "$$a" < "8004DE70" ]] && echo y)
include ../narrow.mk

# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/unpin.py ../elmola/static_gu.py ../tools/cast_calls.py $(BUILD)/cast_index.tsv ../tools/sp_frame.py ../tools/shift_count.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@python3 ../tools/unpin.py $< $(BUILD)/game/$*.unpinned.c
	@python3 ../elmola/static_gu.py $< $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/cast_calls.py rewrite $(BUILD)/cast_index.tsv $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/sp_frame.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(NARROW) $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/shift_count.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(CC) $(N64_BASE) $(call game_incs,$*.c) $(N64_DEFS) $(WRAPDEFS) $(if $(STACKCHECK),-fstack-protector-all) -I$(dir $<) \
	  -fdata-sections -mno-sdata -c $(BUILD)/game/$*.unpinned.c -o $(abspath $@)

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/elmonj_stubs.o: elmonj_stubs.c $(RT)/plat.h $(RT)/gsm_decode.h $(RT)/speech_mix.h
	@mkdir -p $(dir $@)
	@echo CC elmonj_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
