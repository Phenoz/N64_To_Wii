# Tony Hawk's Pro Skater -> Wii (native) build. Work in progress (NOTES.md).
# Built as BattleTanx is (wii/bt1, wii/bt2): the N64 image at its addresses,
# the decomp's C above it.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisites: ../../thps-decomp (the decomp's checkout, with
# decomp-wii.patch) and the player's ROM. The decomp itself need not be built:
# it has no linked ELF; addresses come from its configuration (gen_syms.py)
# and the game's data from the ROM, unpacked at start (thps_stubs.c).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

.DEFAULT_GOAL := all
ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/thps-decomp
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := thps-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
CXX     := powerpc-eabi-g++
NM      := powerpc-eabi-nm
# The N64 image (0x80016AC0-0x80400000) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The game is GCC 2.8.1 C (KMC): implicit int, old-style definitions; char
# is signed, as MIPS GCC's.
# -fno-aggressive-loop-optimizations: see wii/bt2/NOTES.md.
N64_BASE := -g -O2 -std=gnu89 -fsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
N64_DEFS := -D_LANGUAGE_C -DTARGET_N64 -DTARGET_WII -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DNDEBUG -D_FINALROM
N64_CFLAGS := $(N64_BASE) -I$(DECOMP)/include $(N64_DEFS)
# The 17 C++ files (`/* compiler: cc1plus */`), whose functions are extern "C".
N64_CXXFLAGS := $(filter-out -std=gnu89 -Wno-error=%,$(N64_BASE)) -fpermissive -fno-exceptions -fno-rtti -I$(DECOMP)/include $(N64_DEFS)
ULTRA_FLAGS := -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_K \
               -DF3DEX_GBI_2 -DTARGET_WII
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc $(ULTRA_FLAGS)

# Game code: every function of the game image (one file each; the one without
# C is libgcc's __udivdi3, which the Wii's libgcc has).
GAME_SRCS := $(patsubst $(DECOMP)/%,%,$(sort $(wildcard $(DECOMP)/src/funcs/*.c $(DECOMP)/src/nonmatching/*.c)))
CXX_SRCS  := $(patsubst $(DECOMP)/%,%,$(shell grep -l 'compiler: cc1plus' $(DECOMP)/src/funcs/*.c $(DECOMP)/src/nonmatching/*.c))
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)
# libultra (the boot segment, not decompiled): the runtime has the OS; the gu
# maths and the Controller Pak's file system come from ultralib (the
# runtime's contpak.c supplies the block reads and writes under it).
GU_KEEP := mtxutil cosf sinf
PAK_KEEP := contpfs crc pfsallocatefile pfschecker pfsdeletefile pfsfilestate pfsfreeblocks pfsinitpak pfsnumfiles \
            pfsreadwritefile pfsrepairid pfssearchfile pfsselectbank
# The audio library pieces in the boot segment the game's n_audio calls: the
# heap, alCopy, the list links, and the reverb's low-pass and modulation
# helpers (drvrnew.c's _init_lpfilter, reverb.c's _doModFunc; thps.ld).
AUDIO_KEEP := heapinit heapalloc copy sl drvrnew reverb
ULTRA_KEEP := $(GU_KEEP:%=gu/%) $(PAK_KEEP:%=io/%) $(AUDIO_KEEP:%=audio/%)
GAME_OBJS += $(ULTRA_KEEP:%=$(BUILD)/ultra/%.o)

# Calls whose declaration disagrees with the definition about float
# arguments (wii/bt2/gen_float_wrappers.py, NOTES.md): a wrapper per call
# site that converts, and -D<function>=<wrapper> for the files that make
# such calls. The C++ files are read too: they define functions that C
# files call with integers for floats (func_800A4350, the camera's field of
# view: the split-screen cameras' table, read as s32).
# Made again when a source changes (decomp-wii.patch edits declarations);
# the wrappers are numbered, so each file that uses one is rebuilt with it.
-include $(BUILD)/wrappers.mk
$(shell sed -n 's/: WRAPDEFS.*//p' $(BUILD)/wrappers.mk 2>/dev/null | LC_ALL=C sort -u): $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: ../bt2/gen_float_wrappers.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	cd $(DECOMP) && python3 $(CURDIR)/../bt2/gen_float_wrappers.py --extra $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w -I$(DECOMP)/include $(N64_DEFS) -- $(GAME_SRCS)
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_abi.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/thps_stubs.o $(BUILD)/rt/rnc.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"thps"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The test clock (game.conf tick_addr).
TICK_ADDR := 0x800F5664
# The game's microcode is F3DEX2.NoN (no near clipping).
RT_DEFS := -DN64RT_GAME_ENTRY=thps_entry -DN64RT_UCODE_NON $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/thps
	@cp $(TARGET).dol dist/n64wii/thps/boot.dol
	@printf "Put your own Tony Hawk's Pro Skater (USA, Rev 1) ROM here, named thps.z64 (big-endian .z64).\n" > dist/n64wii/thps/README.txt
	@$(PUT_META) dist/n64wii/thps/meta.xml
	@echo packaged dist/

# Everything at an N64 address is the image's (no game file defines a
# variable): the whole range below the program is cleared at start, then
# the entry point unpacks the image there.
N64_FIXED_RANGES := 80016AC0-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o thps.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o thps.ld $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/syms.ld $(BUILD)/tramp.c $(BUILD)/n64_syms.txt &: $(OBJS) gen_syms.py
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_syms.py $(DECOMP) $(BUILD)/undefined.txt $(BUILD)/defined.txt $(BUILD)/syms.ld $(BUILD)/tramp.c $(BUILD)/n64_syms.txt

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
$(BUILD)/tramp.o: $(BUILD)/tramp.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

include ../narrow.mk

# Each file goes through unpin.py first (MIPS register pins, empty asm
# barriers and .set directives mean nothing on the Wii).
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/unpin.py ../tools/shift_count.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@python3 ../tools/unpin.py $< $(BUILD)/game/$*.unpinned.c
	@$(NARROW) $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/shift_count.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(if $(filter $*.c,$(CXX_SRCS)),$(CXX) $(N64_CXXFLAGS) -x c++,$(CC) $(N64_CFLAGS) $(WRAPDEFS)) $(if $(STACKCHECK),-fstack-protector-all) \
	  -I$(dir $<) -fdata-sections -mno-sdata -c $(BUILD)/game/$*.unpinned.c -o $@

$(BUILD)/ultra/%.o: $(ULTRALIB)/src/%.c
	@mkdir -p $(dir $@)
	@echo CC ultra/$*.c
	@$(CC) $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/PRinternal \
	  -I$(ULTRALIB)/include/compiler/gcc -I$(ULTRALIB)/src/$(dir $*) $(ULTRA_FLAGS) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_abi.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/thps_stubs.o: thps_stubs.c rnc.h $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC thps_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall $(THPS_DEBUG_DEFS) -I$(RT) -I. -c $< -o $@

$(BUILD)/rt/rnc.o: rnc.c rnc.h
	@mkdir -p $(dir $@)
	@echo CC rnc.c
	@$(CC) -O2 -Wall $(MACHDEP) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
