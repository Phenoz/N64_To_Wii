# Harvest Moon 64 -> Wii (native) build.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: the decomp has been built once (make in hm64-decomp/) so that
# generated sources exist and hm64.elf is available for address symbols.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/hm64-decomp
BUILD   := build
include $(ROOT)/wii/runtime.mk
# `make SHOTS=1`: the test build that wii/run-headless.sh and
# wii/tools/run-tests.sh use (it plays sd:/<game>/test.txt and dumps frames to
# the debug log). It is a separate program, hm64-wii-test.elf, with its own
# platform objects, so a test build never ends up in a package.
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := hm64-wii$(VARIANT)

CC      := powerpc-eabi-gcc
NM_N64  := mips-linux-gnu-nm

# N64 RAM is 0x80000000-0x80400000; the Wii program is linked above it so the
# game's fixed buffer addresses remain valid memory.
N64_BUFFERS_START := 80238800
N64_RAM_END       := 80400000
LINK_BASE         := 0x80400000

MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# --- game + N64 SDK code: built against the N64 headers only ---------------
N64_DEFS := -DTARGET_WII -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 \
            -DSUPPORT_NAUDIO -DNU_SYSTEM -DF3DEX_GBI_2 -DN_MICRO -DLANG_JAPANESE=0 \
            -DUSE_EPI -DNDEBUG -D_AUDIOVISIBLE -DN_AUDIO -DBUILD_VERSION=7
N64_INCS := -I$(DECOMP) -I$(DECOMP)/include -I$(DECOMP)/src \
            -I$(DECOMP)/lib/nusys-1/include -I$(DECOMP)/lib/libultra/include \
            -I$(DECOMP)/lib/libultra/include/PR -I$(DECOMP)/lib/libmus/include/PR \
            -I$(DECOMP)/lib/libultra/src/libnaudio
# -ffp-contract=off: no fused multiply-add. The game's float comparisons (for
# example which map tiles are in view) depend on N64 rounding, which has none.
# -ftrivial-auto-var-init=zero: the decompiled code reads some locals before
# writing them. On N64 that happened to work; make it deterministic here.
# -fwrapv: signed sums and products wrap round, as on the N64.
# -fno-aggressive-loop-optimizations: some loops run past an array's declared
# end into its neighbour, and GCC would take the declared size to bound them.
N64_CFLAGS := -g -O2 -std=gnu89 -funsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fwrapv -fcommon -w \
              -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) \
              $(MACHDEP) $(N64_DEFS) $(N64_INCS)

# Sources the original build links, minus the fixed-address buffers (those
# become address symbols in n64_syms.ld instead of Wii-side arrays).
GAME_SRCS := $(shell cd $(DECOMP) && find build/src -name '*.o' | sed -e 's|^build/||' -e 's|\.o$$|.c|' | grep -v '^src/buffers/' | LC_ALL=C sort)
GAME_SRCS := $(foreach s,$(GAME_SRCS),$(if $(wildcard $(DECOMP)/$(s)),$(s)))
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

# libultra matrix and trig helpers are portable C: use the originals. The
# game's results (e.g. tile visibility at the screen edge) depend on libultra's
# exact sinf/cosf, not the C library's.
GU_SRCS := lookat mtxutil ortho perspective rotaterpy scale translate sinf cosf
GU_OBJS := $(GU_SRCS:%=$(BUILD)/gu/%.o)

# The game's music driver and its NuSystem glue are used unchanged; only the
# synthesizer underneath (n_audio + RSP microcode) is replaced (audio_naudio.c).
AU_SRCS := lib/libmus/src/player.c lib/libultra/src/audio/heapinit.c lib/libultra/src/audio/heapalloc.c \
           $(addprefix lib/nusys-1/src/nualstl/,nuaustlinit.c nuaustlplayerinit.c nuaustlbankset.c \
             nuaustlseqplayersetdata.c nuaustlseqplayerplay.c nuaustlsndplayerplay.c nuauprenmifuncset.c)
AU_OBJS := $(AU_SRCS:%.c=$(BUILD)/game/%.o)

SHIM_OBJS := $(BUILD)/rt/shim_nusys.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rom_fixups.o

# ROM data built from symbolic sources (it contains pointers to game variables).
FIXUP_OBJS := $(sort $(wildcard $(DECOMP)/build/assets/cutscenes/*.bin.o))

# --- Wii platform code: built against libogc --------------------------------
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
WII_OBJS   := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map \
           -Wl,--section-start,.init=$(LINK_BASE) \
           -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(GU_OBJS) $(AU_OBJS) $(SHIM_OBJS) $(WII_OBJS)

.DEFAULT_GOAL := all

.PHONY: all clean package
all: $(TARGET).dol

# SD card layout: copy dist/* to the card's root (with the launcher, wii/launcher),
# then add your own ROM as n64wii/hm64/hm64.z64.
package: $(TARGET).dol
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/hm64
	@cp $(TARGET).dol dist/n64wii/hm64/boot.dol
	@cp package/icon.png dist/n64wii/hm64/
	@$(PUT_META) dist/n64wii/hm64/meta.xml
	@printf 'Put your own Harvest Moon 64 (USA) ROM here, named hm64.z64 (big-endian .z64).\nOptional: settings.txt (see the README).\n' > dist/n64wii/hm64/README.txt
	@echo packaged dist/

$(TARGET).dol: $(TARGET).elf
	elf2dol $< $@
	@echo built $@

$(TARGET).elf: $(OBJS) $(BUILD)/n64_syms.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/n64_syms.ld $(LIBS) -o $@

$(BUILD)/n64_syms.ld: $(DECOMP)/hm64.elf gen_n64_syms.py
	@mkdir -p $(dir $@)
	$(NM_N64) $< > $(BUILD)/n64_syms.txt
	python3 gen_n64_syms.py $(BUILD)/n64_syms.txt $(N64_BUFFERS_START) $(N64_RAM_END) > $@

$(BUILD)/rom_fixups.c: $(BUILD)/n64_syms.ld gen_rom_fixups.py $(FIXUP_OBJS)
	python3 gen_rom_fixups.py $(BUILD)/n64_syms.txt $(DECOMP)/baserom.us.z64 $@ $(FIXUP_OBJS)

$(BUILD)/rom_fixups.o: $(BUILD)/rom_fixups.c $(RT)/romfix.h
	@echo CC rom_fixups.c
	@$(CC) $(N64_CFLAGS) -I$(RT) -c $< -o $@

# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$*.c"'; python3 $(abspath ../tools/shift_count.py) $*.c -; } | \
	  $(CC) $(N64_CFLAGS) -I$(dir $*) -x c -c - -o $(abspath $@)

$(BUILD)/gu/%.o: $(DECOMP)/lib/libultra/src/gu/%.c
	@mkdir -p $(dir $@)
	@echo CC gu/$*.c
	@$(CC) $(N64_CFLAGS) -I$(DECOMP)/lib/libultra/src/gu -c $< -o $@

$(BUILD)/rt/shim_nusys.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h $(RT)/romfix.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(N64_CFLAGS) -Wall -I$(RT) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	@echo "remove $(BUILD)/ and $(TARGET).elf/.dol by hand to clean"

# A different runtime version (runtime.mk) rebuilds everything. At the end:
# as the first rule it would become the default goal.
$(OBJS): $(RT_STAMP)
