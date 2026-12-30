# Diddy Kong Racing -> Wii (native) build. Work in progress.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../dkr-decomp has been extracted and built once from the
# user's ROM (setup.sh); its ELF supplies address symbols.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/dkr-decomp
BUILD   := build
include $(ROOT)/wii/runtime.mk
N64_ELF := $(DECOMP)/build/dkr.us.v80.elf
# libultra's own headers (decompals/ultralib, fetched by setup.sh): the
# runtime needs F3DEX2's command numbers, which the game's gbi.h lacks.
ULTRALIB := $(ROOT)/toolchain/ultralib
# `make SHOTS=1`: the test build that wii/run-headless.sh and
# wii/tools/run-tests.sh use. It is a separate program, dkr-wii-test.elf,
# with its own platform objects, so a test build never ends up in a package.
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
# Saves to the cartridge (a Controller Pak only for extras): controller 1
# starts with a Rumble Pak (plat_wii.c).
WII_EXTRA += -DN64RT_PAK_OPTIONAL
TARGET  := dkr-wii$(VARIANT)

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
LINK_BASE := 0x80400000
# gSPTaskNum: flips between 0 and 1 on every drawn frame, read once per
# controller poll (once a frame). The test clock.
TICK_ADDR := 0x80123a68
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The game's display lists are F3DDKR (Rare's Fast3D); the runtime translates
# them. NON_MATCHING: the decomp's C for code otherwise kept as assembly, and
# no anti-tamper checks.
N64_DEFS := -D_LANGUAGE_C -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI -DVERSION_us_v80 \
            -DBUILD_VERSION=VERSION_G -DBUILD_VERSION_STRING='"2.0G"' -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 \
            -DNON_MATCHING=1 -DAVOID_UB=1 -DTARGET_WII
N64_INCS := -I$(DECOMP) -I$(DECOMP)/include -I$(DECOMP)/include/libc -I$(DECOMP)/include/PR -I$(DECOMP)/include/sys \
            -I$(DECOMP)/assets -I$(DECOMP)/src -I$(DECOMP)/libultra -I$(DECOMP)/libultra/src/gu \
            -I$(DECOMP)/libultra/src/libc -I$(DECOMP)/libultra/src/io -I$(DECOMP)/libultra/src/sc \
            -I$(DECOMP)/libultra/src/audio -I$(DECOMP)/libultra/src/os -I$(DECOMP)/src/hasm -I$(DECOMP)/src/hasm/ido
# -fwrapv: signed sums and products wrap round, as on the N64.
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size, which GCC would take to bound the loops over them
# (Global Assault's lights, wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu99 -funsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fwrapv -fno-common -w -Wno-error=incompatible-pointer-types \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-tree-pta $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS)
# The runtime is written against F3DEX2's numbers (ultralib's gbi.h).
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_J \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file the original links (its map file), less libultra
# (the runtime replaces it) except the gu maths, the audio sequence players
# (they run on the runtime's synthesizer) and the Controller Pak file system
# (the runtime's contpak.c supplies the block reads and writes under it).
# libultra's scheduler (sc/sched.c) is kept as well: it runs on the
# runtime's RSP task and retrace calls.
# The decomp's C versions of its handwritten assembly (src/hasm/*.c) are
# used; dkr_asm.c has the rest.
LINKED   := $(shell grep -oE 'build/[^ ]+\.c\.o' $(DECOMP)/build/dkr.us.v80.map 2>/dev/null | awk '!s[$$0]++' | \
              sed -e 's|^build/||' -e 's|\.o$$||')
AUDIO_KEEP := bnkf cents2ratio copy cseq cspgetchlvol cspgetstate cspgettempo cspplay cspsetbank cspsetchlvol \
              cspsetpan cspsetseq cspsettempo cspsetvol cspstop event seqpgetfxmix \
              mips1/csplayer mips1/cspgetfadein mips1/cspsetfadein mips1/seqchannel mips1/seqplayer \
              mips1/unknown_064690
PAK_KEEP := contpfs crc pfsallocatefile pfschecker pfsdeletefile pfsfilestate pfsfreeblocks pfsinit pfsnumfiles \
            pfsreadwritefile pfsreformat pfssearchfile
GAME_SRCS := $(filter-out libultra/%,$(LINKED)) $(filter libultra/src/gu/%,$(LINKED)) \
             $(AUDIO_KEEP:%=libultra/src/audio/%.c) $(PAK_KEEP:%=libultra/src/io/%.c) \
             libultra/src/sc/sched.c src/hasm/math_util.c src/hasm/collision.c
GAME_SRCS := $(foreach s,$(sort $(GAME_SRCS)),$(if $(wildcard $(DECOMP)/$(s)),$(s)))
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o) $(BUILD)/game/wii/dkr_asm.o $(BUILD)/game/wii/asm_data.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/dkr_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"dkr"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# N64RT_LINEAR_VOLUME: Rare's own volume rule (libultra/src/audio/env.c).
RT_DEFS := -DN64RT_GAME_ENTRY=mainproc -DN64RT_AUDIO_CLASSIC -DN64RT_LINEAR_VOLUME $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map \
           -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all package objs clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

# SD card layout: copy dist/* to the card's root (with the launcher, wii/launcher),
# then add your own ROM as n64wii/dkr/dkr.z64.
package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/dkr
	@cp $(TARGET).dol dist/n64wii/dkr/boot.dol
	@cp package/icon.png dist/n64wii/dkr/
	@$(PUT_META) dist/n64wii/dkr/meta.xml
	@printf 'Put your own Diddy Kong Racing (USA, Rev 1) ROM here, named dkr.z64 (big-endian .z64).\n' > dist/n64wii/dkr/README.txt
	@echo packaged dist/

# No overlays: code and data from 0x80000400 up to the heap, which starts at
# main_BSS_END (0x8012d9b0 in US 1.1) and runs to the end of RAM.
N64_FIXED_RANGES := 80000400-8012d9b0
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

$(BUILD)/n64_syms.ld: $(OBJS) gen_n64_syms.py $(N64_ELF)
	mips-linux-gnu-readelf -s -W $(N64_ELF) > $(BUILD)/n64_syms.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_n64_syms.py $(BUILD)/n64_syms.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt > $@

# MIPS register pinning used for matching and explicit .bss/.data section
# markers are stripped after preprocessing, so that -fdata-sections gives
# every variable a section of its own for gen_layout.py to place at its N64
# address.
# shift_count.py: shift counts past 31 as MIPS reads them (Taj's challenge
# flags: 1 << (j + 31)).
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$*.c"'; python3 $(ROOT)/wii/tools/shift_count.py $*.c /dev/stdout; } | \
	  $(CC) $(N64_CFLAGS) -I$(dir $*) -E -x c - | \
	  sed -E 's/__asm__ ?\("\$$?[a-z0-9]+"\)//g; s/__asm__ volatile ?\("" *: *: *: *[^)]*\)/(void)0/g; s/__attribute__ ?\(\(section ?\("\.(bss|data)"\)\)\)//g; s/section ?\("\.(bss|data)"\) *, *//g; s/ *, *section ?\("\.(bss|data)"\)//g' | \
	  $(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -x cpp-output -c - -o $(abspath $@)

# The data of the decomp's assembly files (sine and arctangent tables, the
# gzip tables...), turned into C from the decomp's own source.
$(BUILD)/game/wii/asm_data.c: asm_data.py
	@mkdir -p $(dir $@)
	python3 asm_data.py $(DECOMP)/src/hasm/ido/math_util.s $(DECOMP)/src/hasm/collision.s \
	  $(DECOMP)/src/hasm/gzip_asm.s > $@

$(BUILD)/game/wii/asm_data.o: $(BUILD)/game/wii/asm_data.c
	@echo CC asm_data.c
	@$(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/game/wii/%.o: %.c
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(N64_CFLAGS) -Wall -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/dkr_stubs.o: dkr_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC dkr_stubs.c
	@$(CC) $(N64_CFLAGS) -Wall -I$(RT) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

# A different runtime version (runtime.mk) rebuilds everything. At the end:
# as the first rule it would become the default goal.
$(OBJS): $(RT_STAMP)
