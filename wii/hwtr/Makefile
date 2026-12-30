# Hot Wheels Turbo Racing -> Wii (native) build. Work in progress (NOTES.md).
# Built as the Elmo games are (wii/elmola): the N64 image at its addresses,
# the decomp's C above it.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisites: ../../hwtr-decomp, built once (its ELF gives every name's
# address: gen_syms.py), and the player's ROM (the image, loaded at start:
# hwtr_stubs.c).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/hwtr-decomp
N64_ELF := $(DECOMP)/build/hotwheelsturbo.elf
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := hwtr-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80060400-0x80400000: code, data, BSS and the heaps above
# it) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The decomp's include paths and defines (its tools/cc.py).
SDK_INCS := -I$(DECOMP)/include -I$(DECOMP)/tools/ultralib/include -I$(DECOMP)/tools/ultralib/include/PR \
            -I$(DECOMP)/tools/ultralib/include/compiler/gcc -I$(DECOMP)/tools/ultralib/src \
            -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_K -DNDEBUG -DF3DEX_GBI_2 -D_FINALROM
# INCLUDE_ASM_H: include_asm.h is left out (no unit includes assembly; its
# .include of the MIPS label macros would reach the PowerPC assembler).
N64_DEFS := -DTARGET_N64 -DTARGET_WII -DINCLUDE_ASM_H
# gnu89: the decomp is GCC 2.7 C (KMC). char is signed, as MIPS GCC's.
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size (wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu89 -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w -fsigned-char \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_K \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: the game, libmus's audio manager, NuSystem and the game's own
# C library. libultra: the runtime has the OS and the synthesizer (n_audio
# too: hwtr_stubs.c); the gu maths, alCopy and the Controller Pak's
# file system are built (the runtime's contpak.c under it); the audio heap
# is the runtime's (audio_naudio.c).
GU_KEEP  := lookatref mtxutil perspective sinf
PAK_KEEP := contpfs crc pfsallocatefile pfschecker pfsdeletefile pfsfreeblocks pfsinitpak \
            pfsreadwritefile pfsrepairid pfssearchfile pfsselectbank
AU_KEEP  := copy
# The game's own copies of standard C functions (KMC's library) give way to
# newlib's, which libogc also calls before main: the same functions, without
# the game's word-at-a-time reads past the end of a string. Its rand, sin/cos
# and strlwr stay (the game's numbers; strlwr is not in newlib), and so does
# its strcasecmp: it compares in upper case and newlib's in lower, so '_'
# sorts differently, and the file table is binary-searched with it. setmem,
# in memset.c, is in hwtr_stubs.c.
LIBC_DROP := memset ldiv strcat strcmp strcpy tolower toupper
GAME_SRCS := $(filter-out $(LIBC_DROP:%=src/libc/%.c),$(shell cd $(DECOMP) && ls src/*.c src/libmus/*.c src/nusys/*.c src/libc/*.c | LC_ALL=C sort)) \
             $(GU_KEEP:%=src/libultra/gu/%.c) $(PAK_KEEP:%=src/libultra/io/%.c) $(AU_KEEP:%=src/libultra/audio/%.c)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

# Stack locals whose address is taken keep the N64's layout (../tools/
# sp_frame.py). Floats the decomp passes as integer bits: calls through a
# cast (../tools/cast_calls.py) and declarations that disagree with the
# definition (wii/bt2/gen_float_wrappers.py).
$(BUILD)/cast_index.tsv: ../tools/cast_calls.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	@cd $(DECOMP) && python3 $(CURDIR)/../tools/cast_calls.py index $(CURDIR)/$@ $(GAME_SRCS)
-include $(BUILD)/wrappers.mk
$(shell sed -n 's/: WRAPDEFS.*//p' $(BUILD)/wrappers.mk 2>/dev/null | LC_ALL=C sort -u): $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: ../bt2/gen_float_wrappers.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	cd $(DECOMP) && python3 $(CURDIR)/../bt2/gen_float_wrappers.py --extra $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w $(SDK_INCS) $(N64_DEFS) -- $(GAME_SRCS)
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/hwtr_stubs.o $(BUILD)/rt/vitbl.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"hwtr"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# NuSystem's retrace count (nuScRetraceCounter): the test clock (game.conf).
TICK_ADDR := 0x80140E40
RT_DEFS := -DN64RT_GAME_ENTRY=hwtr_entry -DN64RT_AUDIO_CLASSIC -DN64RT_FX_CHUNK=184 -DN64RT_VI_SIZE $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/hwtr
	@cp $(TARGET).dol dist/n64wii/hwtr/boot.dol
	@printf "Put your own Hot Wheels Turbo Racing (USA) ROM here, named hwtr.z64 (big-endian .z64).\n" > dist/n64wii/hwtr/README.txt
	@$(PUT_META) dist/n64wii/hwtr/meta.xml
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses (five: the
# rest of the game's data is the image's); the program goes above.
N64_FIXED_RANGES := 80060400-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

$(BUILD)/n64_readelf.txt: $(N64_ELF)
	@mkdir -p $(BUILD)
	mips-linux-gnu-readelf -s -W $< > $@

$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/syms.ld $(BUILD)/tramp.c &: $(OBJS) gen_syms.py $(BUILD)/n64_readelf.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_syms.py $(BUILD)/n64_readelf.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt \
	  $(BUILD)/syms.ld $(BUILD)/tramp.c

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_readelf.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_readelf.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
$(BUILD)/tramp.o: $(BUILD)/tramp.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

include ../narrow.mk

# Each file goes through unpin.py first (MIPS register pins and empty asm
# barriers). The game's main is hwtr_main (the Wii program has a main).
# -fno-builtin-strlen: the name keyboard's text is declared as one byte
# (`extern u8 gKeyboardText`) and used as a 20-byte buffer; GCC took
# strlen(&gKeyboardText) to be 0, so each letter typed replaced the name
# (Register_PressKey: "AB" came out "B").
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/unpin.py ../tools/cast_calls.py $(BUILD)/cast_index.tsv ../tools/sp_frame.py ../tools/shift_count.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@python3 ../tools/unpin.py $< $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/cast_calls.py rewrite $(BUILD)/cast_index.tsv $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/sp_frame.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(NARROW) $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/shift_count.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(CC) $(N64_BASE) $(SDK_INCS) $(N64_DEFS) $(WRAPDEFS) $(if $(filter src/boot,$*),-Dmain=hwtr_main) \
	  $(if $(STACKCHECK),-fstack-protector-all) -fno-builtin-strlen -I$(dir $<) -fdata-sections -mno-sdata -c $(BUILD)/game/$*.unpinned.c -o $(abspath $@)

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

# libultra's video modes: the game sets the 640 x 480 ones (HPF1, HAF1), and
# N64RT_VI_SIZE reads the frame's size from them; with the runtime's empty
# table everything was drawn at twice the size.
$(BUILD)/rt/vitbl.o: $(ULTRALIB)/src/io/vitbl.c
	@mkdir -p $(dir $@)
	@echo CC ultralib io/vitbl.c
	@$(CC) $(RT_CFLAGS) -I$(ULTRALIB)/src -c $< -o $@

$(BUILD)/rt/hwtr_stubs.o: hwtr_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC hwtr_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) $(RT_EXTRA) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
