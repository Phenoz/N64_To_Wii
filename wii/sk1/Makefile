# Snowboard Kids -> Wii (native) build. Work in progress.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../sk1-decomp has been extracted and built once from the
# user's ROM (./setup.sh): the extraction writes the linker script that lists
# the game's sources and the headers generated from the ROM, and the decomp's
# ELF supplies address symbols.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/sk1-decomp
BUILD   := build
include $(ROOT)/wii/runtime.mk
# `make SHOTS=1`: the test build that wii/run-headless.sh and
# wii/tools/run-tests.sh use (it plays sd:/<game>/test.txt and dumps frames to
# the debug log). It is a separate program, sk1-wii-test.elf, with its own
# platform objects, so a test build never ends up in a package.
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := sk1-wii$(VARIANT)
# The decomp's own Python environment (setup.sh creates it).
PYTHON  := $(DECOMP)/.venv/bin/python

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
LINK_BASE := 0x80400000
# gFrameCounter (s16 in a 4-byte slot): the test clock, read at the same
# address by wii/reference.
TICK_ADDR := 0x801235b0
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The game's display lists are in the F3DEX 1 format (F3DLX microcode).
N64_DEFS := -DVERSION_US=1 -DLANGUAGE_C -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DNDEBUG \
            -DCOMPILING_LIBULTRA -DBUILD_VERSION=VERSION_I -DF3DEX_GBI \
            -D_FINALROM -DNON_MATCHING -DAVOID_UB -DTARGET_WII
N64_INCS := -I$(DECOMP) -I$(DECOMP)/include -I$(DECOMP)/include/PR -I$(DECOMP)/src/ultra/audio \
            -I$(DECOMP)/src/ultra/libc
# -fno-tree-pta: some loops run until a pointer into one variable reaches the
# next variable's address (initMenuAssetHandles); without it GCC decides they
# never meet and compiles endless loops (static_checks.py: endless-loop).
# -fwrapv: signed sums and products wrap round, as on the N64.
# -fno-aggressive-loop-optimizations: some loops run past an array's declared
# end into its neighbour, and GCC would take the declared size to bound them.
N64_BASE := -g -O2 -std=gnu89 -funsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fwrapv -fno-common -w \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-tree-pta $(MACHDEP) $(N64_INCS)
N64_CFLAGS := $(N64_BASE) $(N64_DEFS)
# The runtime (interpreter, libultra shim) is written against F3DEX2's
# numbers; it translates F3DEX 1 lists itself.
RT_CFLAGS := -I$(CURDIR)/include $(N64_BASE) $(filter-out -DF3DEX_GBI,$(N64_DEFS)) -DF3DEX_GBI_2

# Game code: what the decomp links (from the linker script its extraction
# writes), less libultra (the runtime replaces it, except the gu maths) and the
# RSP microcode blobs. The game's main() is renamed so the Wii program has its own.
GAME_SRCS := $(shell grep -o 'build/src/[^ ()]*\.o' $(DECOMP)/snowboardkids.ld 2>/dev/null | LC_ALL=C sort -u | \
               sed -e 's|^build/||' -e 's|\.o$$|.c|')
# libultra's Controller Pak file system is kept too: the runtime's contpak.c
# supplies the block reads and writes under it.
PAK_SRCS  := $(addprefix src/ultra/io/,contpfs.c crc.c pfsallocatefile.c pfschecker.c pfsfilestate.c \
               pfsfreeblocks.c pfsinitpak.c pfsnumfiles.c pfsreadwritefile.c pfsrepairid.c pfssearchfile.c)
GAME_SRCS := $(filter-out src/ultra/% src/rsp/%,$(GAME_SRCS)) $(filter src/ultra/gu/% $(PAK_SRCS),$(GAME_SRCS))
GAME_SRCS := $(foreach s,$(GAME_SRCS),$(if $(wildcard $(DECOMP)/$(s)),$(s)))
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/sk1_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"sk1"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map \
           -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all package objs
all: $(TARGET).elf
objs: $(GAME_OBJS)

# SD card layout: copy dist/* to the card's root (with the launcher, wii/launcher),
# then add your own ROM as n64wii/sk1/sk1.z64.
package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/sk1
	@cp $(TARGET).dol dist/n64wii/sk1/boot.dol
	@cp package/icon.png dist/n64wii/sk1/
	@$(PUT_META) dist/n64wii/sk1/meta.xml
	@printf 'Put your own Snowboard Kids (USA) ROM here, named sk1.z64 (big-endian .z64).\n' > dist/n64wii/sk1/README.txt
	@echo packaged dist/

# Address ranges of the N64 build whose variables are placed at the same
# addresses here. Snowboard Kids has no code overlays: one code segment
# ("main", text/data/bss 0x80000450-0x80160480) and the big buffers
# ("buffers", 0x80160480-0x803ff000). Everything else in the ROM is data the
# game loads to segmented addresses.
N64_FIXED_RANGES := 80000450-803ff000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

$(TARGET).elf: $(OBJS) $(BUILD)/n64_syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/n64_syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.ld
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

$(BUILD)/n64_syms.ld: $(OBJS) gen_n64_syms.py $(DECOMP)/build/snowboardkids.elf
	mips-linux-gnu-readelf -s -W $(DECOMP)/build/snowboardkids.elf > $(BUILD)/n64_syms.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_n64_syms.py $(BUILD)/n64_syms.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt > $@

# The decomp runs its sources through a text converter (menu strings in the
# game's character set). After preprocessing, the decomp's explicit ".bss" and
# ".data" section markers are stripped so that -fdata-sections gives every variable a
# section of its own for gen_layout.py to place at its N64 address.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && $(PYTHON) tools/textconv.py tools/charmap.txt $*.c /dev/stdout \
	    --small-charmap tools/charmap.small.txt --version us | \
	  python3 $(abspath ../tools/shift_count.py) - - | \
	  $(CC) $(N64_CFLAGS) -Dmain=sk1_main -I$(dir $*) -E -x c - | \
	  sed -E 's/__asm__ ?\("\$$?[a-z0-9]+"\)//g; s/__asm__ volatile ?\("" *: *: *: *[^)]*\)/(void)0/g; s/__attribute__ ?\(\(section ?\("\.(bss|data)"\)\)\)//g; s/section ?\("\.(bss|data)"\) *, *//g; s/ *, *section ?\("\.(bss|data)"\)//g' | \
	  $(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -x cpp-output -c - -o $(abspath $@)

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall -DN64RT_GAME_ENTRY=sk1_main -DN64RT_AUDIO_CLASSIC -DN64RT_TICK_ADDR=$(TICK_ADDR) -I$(RT) -c $< -o $@

$(BUILD)/rt/sk1_stubs.o: sk1_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC sk1_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

# A different runtime version (runtime.mk) rebuilds everything. At the end:
# as the first rule it would become the default goal.
$(OBJS): $(RT_STAMP)
