# Snowboard Kids 2 -> Wii (native) build. Work in progress.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../sk2-decomp has been built once from the user's ROM (it
# generates headers from the ROM and its ELF supplies address symbols).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/sk2-decomp
BUILD   := build
include $(ROOT)/wii/runtime.mk
# `make SHOTS=1`: the test build that wii/run-headless.sh and
# wii/tools/run-tests.sh use (it plays sd:/<game>/test.txt and dumps frames to
# the debug log). It is a separate program, sk2-wii-test.elf, with its own
# platform objects, so a test build never ends up in a package.
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := sk2-wii$(VARIANT)
PYTHON  := $(ROOT)/.venv/bin/python

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
NM_N64  := mips-linux-gnu-nm
LINK_BASE := 0x80400000
# gFrameCounter: the test clock, read at the same address by wii/reference.
TICK_ADDR := 0x800ab064
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

N64_DEFS := -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -D__USE_ISOC99 -DF3DEX_GBI_2 -DNDEBUG \
            -D_FINALROM -DNON_MATCHING -DAVOID_UB -DCC_CHECK=1 -DTARGET_WII
N64_INCS := -I$(DECOMP)/include -I$(DECOMP)/lib/ultralib/include -I$(DECOMP)/lib/ultralib/include/PR \
            -I$(DECOMP)/lib/libmus/include/PR -I$(DECOMP)/lib/libmus/src -I$(DECOMP)/lib/f3dex2/PR \
            -I$(DECOMP)/src -I$(DECOMP)/assets/courses -I$(DECOMP)/assets/modelpayload \
            -I$(DECOMP)/build/include
# -fwrapv: signed sums and products wrap round, as on the N64.
# -fno-aggressive-loop-optimizations: some loops run past an array's declared
# end into its neighbour, and GCC would take the declared size to bound them.
N64_CFLAGS := -g -O2 -std=gnu89 -funsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fwrapv -fno-common -w \
              -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP) $(N64_DEFS) $(N64_INCS)

# Game code.
# Only the sources the decomp's own build compiles (some .c files are included
# by others), found from its object files.
GAME_SRCS := $(shell cd $(DECOMP) && find build/src -name '*.o' | sed -e 's|^build/||' -e 's|\.o$$|.c|' | LC_ALL=C sort)
GAME_SRCS := $(foreach s,$(GAME_SRCS),$(if $(wildcard $(DECOMP)/$(s)),$(s)))
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

GU_SRCS := perspective lookat mtxutil mtxcatf mtxcatl normalize ortho rotate rotaterpy scale translate \
           sinf cosf sins coss align frustum position random lookatref
GU_OBJS := $(GU_SRCS:%=$(BUILD)/gu/%.o)

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/sk2_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"sk2"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map \
           -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(GU_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all package
all: $(TARGET).elf

# SD card layout: copy dist/* to the card's root (with the launcher, wii/launcher),
# then add your own ROM as n64wii/sk2/sk2.z64.
package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/sk2
	@cp $(TARGET).dol dist/n64wii/sk2/boot.dol
	@cp package/icon.png dist/n64wii/sk2/
	@$(PUT_META) dist/n64wii/sk2/meta.xml
	@printf 'Put your own Snowboard Kids 2 (USA) ROM here, named sk2.z64 (big-endian .z64).\n' > dist/n64wii/sk2/README.txt
	@echo packaged dist/

# Address ranges of the N64 build whose variables are placed at the same
# addresses here: the main and rand segments and the big buffers. Not the
# overlays: race, cutscene, menus, credits etc. all share 0x800b00c0-0x800bb2b0
# (and the levels 0x800bb2b0 up), and the game copies whichever it needs from
# the cartridge into that range at run time, over anything placed there.
N64_FIXED_RANGES := 80000450-800b00c0,8016a000-803b5000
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

$(BUILD)/n64_syms.ld: $(OBJS) gen_n64_syms.py $(DECOMP)/build/snowboardkids2.elf
	mips-linux-gnu-readelf -s -W $(DECOMP)/build/snowboardkids2.elf > $(BUILD)/n64_syms.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_n64_syms.py $(BUILD)/n64_syms.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt > $@

# The decomp runs its sources through a text converter (string literals in the
# game's character set). After preprocessing, MIPS register pinning used for
# matching is stripped, and so is the decomp's explicit ".bss" section marker
# (alone or inside a longer attribute list, as in BSS_ALIGN),
# so that -fdata-sections gives every variable a section of its own for
# gen_layout.py to place at its N64 address.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && $(PYTHON) tools/textconv.py tools/charmap.txt $*.c - | \
	  python3 $(abspath ../tools/shift_count.py) - - | \
	  $(CC) $(N64_CFLAGS) -I$(dir $*) -E -x c - | \
	  sed -E 's/__asm__ ?\("\$$?[a-z0-9]+"\)//g; s/__asm__ volatile ?\("" *: *: *: *[^)]*\)/(void)0/g; s/__attribute__ ?\(\(section ?\("\.bss"\)\)\)//g; s/section ?\("\.bss"\) *, *//g; s/ *, *section ?\("\.bss"\)//g' | \
	  $(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -x cpp-output -c - -o $(abspath $@)

$(BUILD)/gu/%.o: $(DECOMP)/lib/ultralib/src/gu/%.c
	@mkdir -p $(dir $@)
	@echo CC gu/$*.c
	@$(CC) $(N64_CFLAGS) -I$(DECOMP)/lib/ultralib/src/gu -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(N64_CFLAGS) $(RT_EXTRA) -Wall -DN64RT_GAME_ENTRY=mainproc -DN64RT_AUDIO_CLASSIC -DN64RT_TICK_ADDR=$(TICK_ADDR) -I$(RT) -c $< -o $@

$(BUILD)/rt/sk2_stubs.o: sk2_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC sk2_stubs.c
	@$(CC) $(N64_CFLAGS) -Wall -I$(RT) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

# A different runtime version (runtime.mk) rebuilds everything. At the end:
# as the first rule it would become the default goal.
$(OBJS): $(RT_STAMP)
