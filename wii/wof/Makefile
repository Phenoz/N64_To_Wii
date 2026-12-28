# Wheel of Fortune -> Wii (native) build. Work in progress (NOTES.md).
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../wof-decomp (the decomp's checkout) and the user's ROM.
# The decomp itself need not be built (its compilers are not here): it has
# one file per function, named by address (MATCHED.tsv), and the program's
# data comes from the ROM, at its N64 addresses (as Elmo's Letter
# Adventure's, wii/elmola; the same author).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/wof-decomp
ROM     ?= $(ROOT)/Wheel of Fortune (USA).z64
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := wof-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80000400-0x80400000: the program's code, data, BSS and
# the RAM above it the game uses) sits below the Wii program.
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
ULTRA_INCS := -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
              -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_J
RT_CFLAGS := $(N64_BASE) $(ULTRA_INCS) -DF3DEX_GBI_2 -DTARGET_WII
# The library units: libultra's headers and its sources' own.
LIB_CFLAGS := $(N64_BASE) $(ULTRA_INCS) -I$(ULTRALIB)/src/audio -I$(ULTRALIB)/src/gu -I$(ULTRALIB)/src -DF3DEX_GBI \
              $(N64_DEFS)

# Game code: the game's own units (units.py game, self-contained: each
# declares what it uses). Library: one copy of each library source the
# build keeps (units.py lib: the sequence and sound players, gu, the
# scheduler); the runtime has the OS and the synthesizer. wof_lib.c gives
# the library functions the game calls by address their own types.
GAME_SRCS := $(shell python3 units.py $(DECOMP) game)
LIB_SRCS  := $(shell python3 units.py $(DECOMP) lib)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)
LIB_OBJS  := $(LIB_SRCS:%.c=$(BUILD)/lib/%.o)

# Stack locals whose address is taken keep the N64's layout (../tools/
# sp_frame.py). Floats the decomp passes as integer bits, as MIPS o32
# allows: calls through a cast or a declaration with no parameters
# (../tools/cast_calls.py, rewritten in each file's copy) and declarations
# that disagree with the definition (wii/bt2/gen_float_wrappers.py: a
# wrapper per call, -D<function>=<wrapper> for the files that make such
# calls). Both see wof_lib.c's definitions of the library functions.
$(BUILD)/cast_index.tsv: ../tools/cast_calls.py $(addprefix $(DECOMP)/,$(GAME_SRCS)) wof_lib.c
	@mkdir -p $(BUILD)
	@cd $(DECOMP) && python3 $(CURDIR)/../tools/cast_calls.py index $(CURDIR)/$@ $(GAME_SRCS) $(CURDIR)/wof_lib.c
-include $(BUILD)/wrappers.mk
$(shell sed -n 's/: WRAPDEFS.*//p' $(BUILD)/wrappers.mk 2>/dev/null | LC_ALL=C sort -u): $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: ../bt2/gen_float_wrappers.py $(addprefix $(DECOMP)/,$(GAME_SRCS)) wof_lib.c
	@mkdir -p $(BUILD)
	cd $(DECOMP) && python3 $(CURDIR)/../bt2/gen_float_wrappers.py --extra $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w $(ULTRA_INCS) $(N64_DEFS) -- $(GAME_SRCS) $(CURDIR)/wof_lib.c
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/wof_stubs.o $(BUILD)/rt/wof_lib.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"wof"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The test clock (game.conf): the main thread's retrace count (the low word
# of the u64 D_800FB810). The controller thread gives the SI event the
# queue it reads the controllers with (func_8000420C): the runtime sends
# only the event then (N64RT_CONT_EVENT_ONLY).
TICK_ADDR := 0x800FB814
RT_DEFS := -DN64RT_GAME_ENTRY=wof_entry -DN64RT_AUDIO_CLASSIC -DN64RT_CONT_EVENT_ONLY $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(LIB_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS) $(LIB_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/wof
	@cp $(TARGET).dol dist/n64wii/wof/boot.dol
	@printf "Put your own Wheel of Fortune (USA) ROM here, named wof.z64 (big-endian .z64).\n" > dist/n64wii/wof/README.txt
	@cp package/meta.xml dist/n64wii/wof/
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses (none: the
# game's data is the image's); the program goes above.
N64_FIXED_RANGES := 80003400-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

# Two links: the first finds which N64 functions exist on the Wii (for the
# trampoline table), the second has the table.
$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o wof.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o wof.ld $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/syms.ld $(BUILD)/n64_syms.txt $(BUILD)/tramp.c &: $(OBJS) gen_syms.py
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_syms.py $(DECOMP) $(BUILD)/undefined.txt $(BUILD)/defined.txt \
	  $(BUILD)/n64_syms.txt $(BUILD)/syms.ld $(BUILD)/tramp.c

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
$(BUILD)/tramp.o: $(BUILD)/tramp.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

# Each game file goes through unpin.py first (MIPS register pins and empty
# asm barriers), then the call and stack-frame rewrites above.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/unpin.py ../tools/cast_calls.py $(BUILD)/cast_index.tsv ../tools/sp_frame.py ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@python3 ../tools/unpin.py $< $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/cast_calls.py rewrite $(BUILD)/cast_index.tsv $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/sp_frame.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/shift_count.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(CC) $(N64_BASE) $(N64_DEFS) $(WRAPDEFS) $(if $(STACKCHECK),-fstack-protector-all) -I$(dir $<) \
	  -fdata-sections -mno-sdata -c $(BUILD)/game/$*.unpinned.c -o $(abspath $@)

$(BUILD)/lib/%.o: $(DECOMP)/%.c
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(LIB_CFLAGS) $(if $(STACKCHECK),-fstack-protector-all) -I$(dir $<) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/wof_stubs.o $(BUILD)/rt/wof_lib.o: $(BUILD)/rt/%.o: %.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
