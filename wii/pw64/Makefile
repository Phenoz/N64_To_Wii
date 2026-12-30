# Pilotwings 64 -> Wii (native) build. Work in progress.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../pw64-decomp has been extracted and built once from the
# user's ROM (setup.sh); its ELF supplies address symbols.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/pw64-decomp
BUILD   := build
include $(ROOT)/wii/runtime.mk
N64_ELF := $(DECOMP)/build/pilotwings64.us.elf
# `make SHOTS=1`: the test build that wii/run-headless.sh and
# wii/tools/run-tests.sh use. It is a separate program, pw64-wii-test.elf,
# with its own platform objects, so a test build never ends up in a package.
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := pw64-wii$(VARIANT)

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
LINK_BASE := 0x80400000
# gGfxFrameCount: frames drawn, one per game step. The test clock.
TICK_ADDR := 0x80249214
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The game's display lists are in the original Fast3D format (gbi.h without
# F3DEX_GBI); the runtime translates them.
N64_DEFS := -D_LANGUAGE_C -D_FINALROM -DWIN32 -DNDEBUG -DTARGET_N64 -DCOMPILING_LIBULTRA -DVERSION_US \
            -DBUILD_VERSION=VERSION_D -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DNON_MATCHING -DTARGET_WII
N64_INCS := -I$(DECOMP) -I$(DECOMP)/src -I$(DECOMP)/include -I$(DECOMP)/include/kernel -I$(DECOMP)/include/libultra \
            -I$(DECOMP)/include/libultra/PR -I$(DECOMP)/include/libultra/compiler/ido -I$(DECOMP)/bin
# -fwrapv: signed sums and products wrap round, as on the N64.
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size, which GCC would take to bound the loops over them
# (Global Assault's lights, wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu89 -funsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fwrapv -fno-common -w \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-tree-pta $(MACHDEP) $(N64_INCS)
N64_CFLAGS := $(N64_BASE) $(N64_DEFS)
# The runtime (interpreter, libultra shim) is written against F3DEX2's
# numbers and translates Fast3D lists itself.
RT_CFLAGS := $(N64_BASE) $(N64_DEFS) -DF3DEX_GBI_2

# Game code: what the decomp links into RAM (entry, kernel and app segments,
# from its linker script), less libultra (the runtime replaces it) except the
# audio sequence and sound players, which run on the runtime's synthesizer.
GAME_SRCS := $(shell awk '/^ *\.(entry|kernel|app) /,/^ *\.filetable /' $(DECOMP)/build/pilotwings64.us.ld 2>/dev/null | \
               grep -oE 'build/src/[^ ()]*\.o' | LC_ALL=C sort -u | sed -e 's|^build/||' -e 's|\.o$$|.c|')
AUDIO_KEEP := bnkf cents2ratio copy cseq csplayer event seq seqpgetstate seqplayer seqpplay seqpsetbank seqpsetseq \
              seqpsettempo seqpsetvol seqpstop sndpallocate sndpdeallocate sndpgetstate sndplayer sndpplay \
              sndpsetfxmix sndpsetpan sndpsetpitch sndpsetsound sndpsetvol sndpstop
# libultra's sprite library (sp/) only builds display lists: kept too.
GAME_SRCS := $(filter-out src/libultra/% src/rsp/%,$(GAME_SRCS)) \
             $(filter $(AUDIO_KEEP:%=src/libultra/audio/%.c) src/libultra/sp/%,$(GAME_SRCS))
GAME_SRCS := $(foreach s,$(GAME_SRCS),$(if $(wildcard $(DECOMP)/$(s)),$(s)))
# C versions of the decomp's handwritten assembly (kernel_asm.c), placed like
# game code.
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o) $(BUILD)/game/wii/kernel_asm.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/pw64_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"pw64"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The game's microcode does no near clipping (PORTING.md).
RT_DEFS := -DN64RT_GAME_ENTRY=bootproc -DN64RT_UCODE_NON -DN64RT_AUDIO_CLASSIC $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map \
           -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all package objs clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

# SD card layout: copy dist/* to the card's root (with the launcher, wii/launcher),
# then add your own ROM as n64wii/pw64/pw64.z64.
package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/pw64
	@cp $(TARGET).dol dist/n64wii/pw64/boot.dol
	@cp package/icon.png dist/n64wii/pw64/
	@$(PUT_META) dist/n64wii/pw64/meta.xml
	@printf 'Put your own Pilotwings 64 (USA) ROM here, named pw64.z64 (big-endian .z64).\n' > dist/n64wii/pw64/README.txt
	@echo packaged dist/

# No overlays: the code and data (entry, kernel, app, file table) sit at
# 0x80200050-0x80381470 with one layout. The rest of N64 RAM is the game's
# heap and frame buffers, by address.
N64_FIXED_RANGES := 80200050-80381470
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
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$*.c"'; python3 $(abspath ../tools/shift_count.py) $*.c -; } | \
	  $(CC) $(N64_CFLAGS) -I$(dir $*) -E -x c - | \
	  sed -E 's/__asm__ ?\("\$$?[a-z0-9]+"\)//g; s/__asm__ volatile ?\("" *: *: *: *[^)]*\)/(void)0/g; s/__attribute__ ?\(\(section ?\("\.(bss|data)"\)\)\)//g; s/section ?\("\.(bss|data)"\) *, *//g; s/ *, *section ?\("\.(bss|data)"\)//g' | \
	  $(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -x cpp-output -c - -o $(abspath $@)

$(BUILD)/game/wii/%.o: %.c
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(N64_CFLAGS) -Wall -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/pw64_stubs.o: pw64_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC pw64_stubs.c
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
