# Hybrid Heaven -> Wii (native) build. Work in progress (NOTES.md).
# As Hot Wheels (wii/hwtr): the N64 program at its addresses, the decomp's C
# above it; the game loads its overlays into their slots itself, and each
# load points the overlay's function addresses at its Wii functions.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisites: ../../hh-decomp, built once (its ELF gives every name's
# address: gen_syms.py), and the player's ROM.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/hh-decomp
N64_ELF := $(DECOMP)/build/hybridheaven.elf
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := hh-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)
# What is made from the list of linked objects, which differ between the
# release and the test build: with one directory for both, whichever was
# built second linked the first one's objects (a card's "test" programs
# were the release, 2026-12-23).
LNK     := $(BUILD)/link$(VARIANT)

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80003400-0x80400000: code, data, BSS, the overlay slots
# and the heaps) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The decomp's include paths (its Makefile); its headers are its own.
SDK_INCS := -I$(DECOMP)/include -I$(DECOMP)/src -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -D_FINALROM -DNDEBUG
# __unaligned: IDO's qualifier for a misaligned store; the PowerPC stores
# integers misaligned itself.
N64_DEFS := -DTARGET_N64 -DTARGET_WII -D__unaligned=
# gnu89: the decomp is IDO C. Plain char is unsigned, as IDO's without -signed.
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size (wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu89 -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w -funsigned-char \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_K \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file of the decomp but its data (src/data: the game
# loads the data with the code, from the ROM, at their N64 addresses) and
# the placeholders of the libultra units (built from ultralib's source in
# the decomp; here the runtime's).
# Also left out: the game's own copies of libultra's PI manager and
# synthesizer (the runtime's).
GAME_DROP := src/main/8002AC60.c src/main/8002C1D0.c
GAME_SRCS := $(filter-out $(GAME_DROP),$(shell cd $(DECOMP) && find src -name '*.c' -not -path 'src/data/*' \
               -not -path 'src/asm_sdk/*' | \
               xargs grep -L '^/\* libultra 2.0J: built from\|^/\* hand-written assembly: built from' | LC_ALL=C sort))
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

# libultra units the runtime does not have, from ultralib's source: the
# matrix functions, the sound banks' setup, and the Controller Pak's file system (2.0J's, as the
# game's own osPfsInitPak expects). All of it: without the file calls (find,
# read and write, allocate...) the runtime's stand-ins answered "no pak", and
# Game Start said no Controller Pak was connected.
ULTRA_GU := gu/cosf gu/sinf gu/lookat gu/lookathil gu/ortho gu/perspective
ULTRA_J  := io/contpfs io/crc io/pfsselectbank io/pfschecker io/pfsrepairid \
            io/pfsallocatefile io/pfsdeletefile io/pfsfilestate io/pfsfreeblocks io/pfsnumfiles \
            io/pfsreadwritefile io/pfssearchfile
ULTRA_AU := audio/bnkf
ULTRA_OBJS := $(ULTRA_GU:%=$(BUILD)/ultra/%.o) $(ULTRA_J:%=$(BUILD)/ultra/%.o) $(ULTRA_AU:%=$(BUILD)/ultra/%.o)

# Stack locals whose address is taken keep the N64's layout (../tools/
# sp_frame.py). Floats the decomp passes as integer bits: calls through a
# cast (../tools/cast_calls.py) and declarations that disagree with the
# definition (wii/bt2/gen_float_wrappers.py).
$(BUILD)/cast_index.tsv: ../tools/cast_calls.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(BUILD)
	@cd $(DECOMP) && python3 $(CURDIR)/../tools/cast_calls.py index $(CURDIR)/$@ $(GAME_SRCS)
-include $(BUILD)/wrappers.mk
$(shell sed -n 's/: WRAPDEFS.*//p' $(BUILD)/wrappers.mk 2>/dev/null | LC_ALL=C sort -u): $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: ../bt2/gen_float_wrappers.py $(addprefix $(DECOMP)/,$(GAME_SRCS)) $(BUILD)/n64_readelf.txt
	@mkdir -p $(BUILD)
	cd $(DECOMP) && python3 $(CURDIR)/../bt2/gen_float_wrappers.py --extra --renames --aliases $(CURDIR)/$(BUILD)/n64_readelf.txt $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w $(SDK_INCS) $(N64_DEFS) -- $(GAME_SRCS)
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/hh_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"hh"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
TICK_ADDR := 0x80089358
RT_DEFS := -DN64RT_GAME_ENTRY=hh_entry -DN64RT_AUDIO_CLASSIC $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

# The game's 3D microcode (its text at 0x800351A0, gGspF3dexFifoText in the
# decomp) is F3DEX2 2.06 ("RSP Gfx ucode F3DEX fifo 2.06"), the runtime's
# default: naming it F3DEX 1.x (as this build once did) decoded the stage's
# lists in the old format, which never reached their end (4 million
# commands a frame, the game at a tenth of its speed).
LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(ULTRA_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/hh
	@cp $(TARGET).dol dist/n64wii/hh/boot.dol
	@printf "Put your own Hybrid Heaven (USA) ROM here, named hh.z64 (big-endian .z64).\n" > dist/n64wii/hh/README.txt
	@$(PUT_META) dist/n64wii/hh/meta.xml
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses: main's and
# file 8's (the one overlay with a slot of its own); the program goes above.
# The other overlays' are placed by gen_syms.py.
N64_FIXED_RANGES := 80000400-801BF1A0
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

$(BUILD)/n64_readelf.txt $(BUILD)/n64_sections.txt &: $(N64_ELF)
	@mkdir -p $(BUILD)
	mips-linux-gnu-readelf -s -W $< > $(BUILD)/n64_readelf.txt
	mips-linux-gnu-readelf -S -W $< > $(BUILD)/n64_sections.txt

# The objects as linked: each overlay's copy of a name other overlays in
# its slot also define, renamed (hh_ovl_objs.py).
# And their statics, set to their first values at each load of the overlay.
$(LNK)/link_objs.txt $(LNK)/ovl_defs.txt $(LNK)/ovl_statics.c &: $(OBJS) hh_ovl_objs.py $(BUILD)/n64_sections.txt
	@mkdir -p $(LNK)
	python3 hh_ovl_objs.py $(BUILD)/n64_sections.txt $(LNK)/ren $(LNK)/link_objs.txt $(LNK)/ovl_defs.txt \
	  $(LNK)/ovl_statics.c $(OBJS)
$(LNK)/ovl_statics.o: $(LNK)/ovl_statics.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

$(TARGET).elf: $(LNK)/link_objs.txt $(LNK)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(LNK)/tramp.o $(LNK)/ovl_statics.o
	$(CC) $(LDFLAGS) @$(LNK)/link_objs.txt $(BUILD)/layout.o $(LNK)/tramp.o $(LNK)/ovl_statics.o $(LNK)/syms.ld \
	  -specs=$(BUILD)/layout.specs \
	  $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(LNK)/syms.ld $(LNK)/tramp.c &: $(LNK)/link_objs.txt gen_syms.py $(BUILD)/n64_readelf.txt $(BUILD)/n64_sections.txt
	$(NM) -u $$(cat $(LNK)/link_objs.txt) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(LNK)/undefined.txt
	$(NM) -g --defined-only $$(cat $(LNK)/link_objs.txt) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(LNK)/defined.txt
	python3 gen_syms.py $(BUILD)/n64_readelf.txt $(BUILD)/n64_sections.txt $(LNK)/undefined.txt $(LNK)/defined.txt \
	  $(LNK)/ovl_defs.txt $(LNK)/syms.ld $(LNK)/tramp.c

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_readelf.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_readelf.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
$(LNK)/tramp.o: $(LNK)/tramp.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

include ../narrow.mk

# Each file goes through hh_fix.py (GCC's reading of some IDO C), then
# unpin.py (MIPS register pins and empty asm
# barriers) and others; last ido_unsigned.py (negative floats cast to
# unsigned, as IDO did). The game's main is hh_main (the Wii program has a main).
$(BUILD)/game/%.o: $(DECOMP)/%.c hh_fix.py argfix.txt $(BUILD)/n64_readelf.txt ../tools/unpin.py ../tools/cast_calls.py $(BUILD)/cast_index.tsv ../tools/sp_frame.py ../tools/shift_count.py ../tools/ido_unsigned.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@python3 hh_fix.py $< $(BUILD)/game/$*.fixed.c $(BUILD)/n64_readelf.txt
	@python3 ../tools/unpin.py $(BUILD)/game/$*.fixed.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/cast_calls.py rewrite $(BUILD)/cast_index.tsv $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/sp_frame.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(NARROW) $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/shift_count.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@python3 ../tools/ido_unsigned.py $(BUILD)/game/$*.unpinned.c $(BUILD)/game/$*.unpinned.c
	@$(CC) $(N64_BASE) $(SDK_INCS) $(N64_DEFS) $(WRAPDEFS) -Dmain=hh_main \
	  $(if $(STACKCHECK),-fstack-protector-all) -I$(dir $<) -fdata-sections -mno-sdata -c $(BUILD)/game/$*.unpinned.c -o $(abspath $@)

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

# Enemy 0xF5's start routine, called by its address as the other enemies'
# are (func_8038XXXX, whichever enemy file is loaded there). The decomp names
# this one after a cutscene function at the same address (file 100), which
# the link would take.
$(BUILD)/game/src/file011/80228C20.o: SDK_INCS += -DdemoSoundInitHook=func_8038D7D4

$(BUILD)/ultra/gu/%.o: $(ULTRALIB)/src/gu/%.c
	@mkdir -p $(dir $@)
	@echo CC ultralib $*.c
	@$(CC) $(RT_CFLAGS) -I$(ULTRALIB)/src -c $< -o $@
$(BUILD)/ultra/audio/%.o: $(ULTRALIB)/src/audio/%.c
	@mkdir -p $(dir $@)
	@echo CC ultralib $*.c
	@$(CC) $(RT_CFLAGS) -I$(ULTRALIB)/src -c $< -o $@
$(BUILD)/ultra/io/%.o: $(ULTRALIB)/src/io/%.c
	@mkdir -p $(dir $@)
	@echo CC ultralib $*.c
	@$(CC) $(RT_CFLAGS) -UBUILD_VERSION -DBUILD_VERSION=VERSION_J -I$(ULTRALIB)/src -c $< -o $@

$(BUILD)/rt/hh_stubs.o: hh_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC hh_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
