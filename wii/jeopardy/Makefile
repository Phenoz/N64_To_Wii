# Jeopardy! -> Wii (native) build. Work in progress (NOTES.md).
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../jeopardy-decomp (the decomp's checkout) and the user's
# ROM. The decomp itself need not be built (its toolchain, N64 Decomp Kit,
# is not here): units and addresses come from its link/units.tsv and symbol
# lists (gen_units.py, gen_syms.py), and the program's data from the ROM, at
# its N64 addresses (as Rugrats' and the Elmo games').

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/jeopardy-decomp
ROM     ?= $(ROOT)/Jeopardy! (USA).z64
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := jeopardy-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80000400-0x80400000, the program's code, data, BSS and the
# RAM above it the game uses) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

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
# libultra's own C the game keeps (below): the SDK the game was built with,
# 2.0H.
ULTRA_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_H \
             -DF3DEX_GBI -DTARGET_WII

# Game code: every C unit of the decomp's link/units.tsv outside the
# libraries (gen_units.py). The libraries' units are left out: the runtime
# has the OS and the synthesizer, newlib and libgcc the C library and the
# 64-bit division; the gu maths and libaudio's sequence and sound players
# are ultralib's C (the same SDK; gen_syms.py names them by the decomp's
# sdk_symbols.txt).
-include $(BUILD)/units.mk
$(BUILD)/units.mk: gen_units.py $(DECOMP)/link/units.tsv
	@mkdir -p $(BUILD)
	python3 gen_units.py $(DECOMP) $@
GU_KEEP := cosf lookat mtxcatf mtxutil perspective rotaterpy scale sinf translate
AUDIO_KEEP := bnkf cents2ratio copy cseq csplayer cspplay cspsetbank cspsetseq cspstop event seq seqplayer \
              sndplayer sndpallocate sndpdeallocate sndpgetstate sndpplay sndpsetfxmix sndpsetpan sndpsetpitch \
              sndpsetsound sndpsetvol sndpstop
ULTRA_KEEP := $(GU_KEEP:%=gu/%) $(AUDIO_KEEP:%=audio/%)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)
ULTRA_OBJS := $(ULTRA_KEEP:%=$(BUILD)/ultra/%.o)

# Stack locals whose address is taken keep the N64's layout (../tools/
# sp_frame.py: the code reads a local's neighbours through its address).
# Floats the decomp passes as integer bits, as MIPS o32 allows: calls
# through a cast (../tools/cast_calls.py, rewritten in each file's copy)
# and declarations that disagree with the definition (wii/bt2/
# gen_float_wrappers.py: a wrapper per call, -D<function>=<wrapper> for
# the files that make such calls).
# The libraries' units are indexed too (LIB_SRCS): the game calls libultra
# by address with such arguments (guPerspective, guLookAt, guScale in
# func_80009AF0), and those units give the parameters (ultralib's own
# functions, which stand in for them, take the same).
# Not alInit and alClose: their units were lifted with one parameter too
# few (the N64 left the other in a register for alSynNew/alSynDelete), so
# the call lost alInit's config: the runtime's synthesizer took garbage for
# its rate, and its players ran once and never again (no sound). Without a
# definition the calls pass their arguments as they are.
LIB_SHORT_DEFS := src/main/func_8003D534.c src/main/func_8003D4FC.c
DEF_SRCS = $(GAME_SRCS) $(filter-out $(LIB_SHORT_DEFS),$(LIB_SRCS))
$(BUILD)/cast_index.tsv: ../tools/cast_calls.py $(BUILD)/units.mk $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	@cd $(DECOMP) && python3 $(CURDIR)/../tools/cast_calls.py index $(CURDIR)/$@ $(DEF_SRCS)
# (Only once units.mk has been read: made on make's first pass, the
# wrappers would cover no files.)
ifneq ($(GAME_SRCS),)
-include $(BUILD)/wrappers.mk
endif
$(shell sed -n 's/: WRAPDEFS.*//p' $(BUILD)/wrappers.mk 2>/dev/null | LC_ALL=C sort -u): $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: ../bt2/gen_float_wrappers.py $(BUILD)/units.mk $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	@cd $(DECOMP) && python3 $(CURDIR)/../bt2/gen_float_wrappers.py --extra $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w -I$(DECOMP)/src/main $(N64_DEFS) -- $(DEF_SRCS)
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o \
            $(BUILD)/rt/jeopardy_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"jeopardy"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The test clock (game.conf): the retrace count's low word.
TICK_ADDR := 0x80156EE4
# N64RT_CONT_EVENT_ONLY: the game's controller thread (func_80008190) takes
# its SI event and controller reads on one queue of one message and reads
# each message as a pointer: the runtime's extra completion message was read
# at address 0 and the SI event lost, so the main loop waited for good.
RT_DEFS := -DN64RT_GAME_ENTRY=jeopardy_entry -DN64RT_AUDIO_CLASSIC -DN64RT_VI_SIZE -DN64RT_CONT_EVENT_ONLY $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(ULTRA_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS) $(ULTRA_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/jeopardy
	@cp $(TARGET).dol dist/n64wii/jeopardy/boot.dol
	@printf "Put your own Jeopardy! (USA) ROM here, named jeopardy.z64 (big-endian .z64).\n" > dist/n64wii/jeopardy/README.txt
	@cp package/meta.xml dist/n64wii/jeopardy/
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses (none: the
# game's data is the image's); the program goes above.
N64_FIXED_RANGES := 80003400-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

# Two links: the first finds which N64 functions exist on the Wii (for the
# trampoline table), the second has the table.
$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o jeopardy.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o jeopardy.ld $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/syms.ld $(BUILD)/n64_syms.txt $(BUILD)/tramp.c &: $(OBJS) gen_syms.py names.txt
	@$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	@$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_syms.py $(DECOMP) names.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt \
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
# barriers), then the call and stack-frame rewrites above. Units include
# only n64dk_lift.h (src/main); donor units get Wheel of Fortune's names
# mapped to Jeopardy!'s (UNIT_DEFS, gen_units.py).
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/unpin.py ../tools/cast_calls.py $(BUILD)/cast_index.tsv ../tools/sp_frame.py ../tools/shift_count.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@python3 ../tools/unpin.py $< $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/cast_calls.py rewrite $(BUILD)/cast_index.tsv $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/sp_frame.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(NARROW) $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/shift_count.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(CC) $(N64_BASE) -I$(DECOMP)/src/main $(N64_DEFS) $(UNIT_DEFS) $(WRAPDEFS) $(if $(STACKCHECK),-fstack-protector-all) \
	  -I$(dir $<) -fdata-sections -mno-sdata -c $(BUILD)/game/$*.unpinned.c -o $(abspath $@)

$(BUILD)/ultra/%.o: $(ULTRALIB)/src/%.c
	@mkdir -p $(dir $@)
	@echo CC ultra/$*.c
	@$(CC) $(ULTRA_CFLAGS) -I$(ULTRALIB)/src/$(dir $*) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/jeopardy_stubs.o: jeopardy_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC jeopardy_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
