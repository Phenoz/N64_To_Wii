# Turok 2: Seeds of Evil -> Wii (native) build. Work in progress (NOTES.md).
#
#   source ../../toolchain/env.sh && make
#
# Needs ../../turok2-decomp (setup.sh clones it and applies decomp-wii.patch).
# No N64 build: the decomp's versions/port_layout.us.json gives every symbol's
# N64 address and size (layout2readelf.py turns it into what the runtime's
# tools read from an ELF).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/turok2-decomp
BUILD   := build
include $(ROOT)/wii/runtime.mk
LAYOUT  := $(DECOMP)/versions/port_layout.us.json
ULTRALIB := $(DECOMP)/lib/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := turok2-wii$(VARIANT)

SHELL   := /bin/bash
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# 8 MB, an Expansion Pak (NOTES.md): the Wii program sits above the N64 RAM.
# TICK_ADDR is gFrameCount, the test clock (game.conf).
LINK_BASE := 0x80800000
TICK_ADDR := 0x800B6D18
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The decomp's defines (its Makefile), without TARGET_PORT: that is the PC
# port's (64-bit and little-endian fix-ups the Wii does not need).
N64_DEFS := -D_LANGUAGE_C -DTARGET_N64 -DTARGET_WII -D_FINALROM -DNDEBUG -DF3DEX_GBI_2 -DBUILD_VERSION=VERSION_I \
            -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DGAME_VERSION='"us"' -DT2_LABEL_PREFIX='""'
N64_INCS := -I$(DECOMP) -I$(DECOMP)/include -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR \
            -I$(ULTRALIB)/include/PRinternal -I$(ULTRALIB)/include/compiler/gcc
# Plain char is signed in the game's code (SN64 GCC on MIPS). gnu89 inline:
# DEFERRED functions are `inline` and called from other files.
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size (wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu99 -fgnu89-inline -fsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations \
            -fno-common -fwrapv -w \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-tree-pta $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_I \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: the engine (src/us/code) and the first VM module (src/us/vm1).
# Not libgcc (the Wii has its own), libultra (the runtime) or HostIo (SN's
# debug host), nor its copy of osPiStartDma (the runtime's). The second VM module (vm2) is a copy nothing calls.
GAME_SRCS := $(patsubst $(DECOMP)/%,%,$(shell find $(DECOMP)/src/us/code $(DECOMP)/src/us/vm1 -name '*.c' \
               -not -path '*/code/libgcc/*' -not -path '*/code/libultra/*' -not -path '*/code/HostIo/*' -not -path '*/code/osPiStartDma/*' | LC_ALL=C sort))
# The decomp's ABI adapters (port/game/t2abi.c): calls whose caller and callee
# disagree on types in a way MIPS does not see and the PowerPC does (a float
# passed as its bits, a CVector3 as three words). decomp-wii.patch turns on
# the redirects to them (NOTES.md).
GAME_SRCS += port/game/t2abi.c
# libultra pieces the game uses on top of the runtime: the sequence and sound
# players (on the runtime's synthesizer, audio_naudio.c classic mode), the gu
# maths, and the Controller Pak file system (contpak.c under it).
AUDIO_KEEP := bnkf cents2ratio copy cseq seq seqplayer csplayer cspgetstate cspplay cspsetbank cspsetfxmix cspsetseq cspsetvol \
              cspstop event sndplayer sndpallocate sndpdeallocate sndpgetstate sndpplay sndpsetfxmix sndpsetpan \
              sndpsetpitch sndpsetpriority sndpsetsound sndpsetvol sndpstop
GU_KEEP := cosf sinf lookat mtxutil ortho perspective
PAK_KEEP := contpfs crc pfsallocatefile pfschecker pfsdeletefile pfsfilestate pfsfreeblocks pfsinitpak pfsnumfiles \
            pfsreadwritefile pfsrepairid pfssearchfile pfsselectbank
ULTRA_KEEP := $(AUDIO_KEEP:%=audio/%) $(GU_KEEP:%=gu/%) $(PAK_KEEP:%=io/%)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o) $(ULTRA_KEEP:%=$(BUILD)/ultra/%.o)

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/turok2_stubs.o $(BUILD)/rt/code_table.o $(BUILD)/rt/rnc.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"turok2"' -DN64RT_RAM_SIZE=0x800000 $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The game's microcode does no near clipping (PORTING.md).
RT_DEFS := -DN64RT_GAME_ENTRY=turok2_entry -DN64RT_UCODE_NON -DN64RT_AUDIO_CLASSIC -DN64RT_AI_FIFO_STATUS -DN64RT_SAMPLE_BASE=gAudioRomBase -DN64RT_STREAM_NEXT=adecNextFrame -DN64RT_STREAM_LEN=256 -DN64RT_VI_SIZE -DN64RT_RAM_SIZE=0x800000 \
           $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

# Variables at their N64 addresses: KSEG0 (the engine's rodata and data,
# libultra's, the BSS and heap) up to 0x80800000: the game gets an Expansion
# Pak (NOTES.md), as the reference runs in Mupen have. The VM module's data sits
# at 0x004xxxxx through the TLB and keeps ordinary Wii addresses.
N64_FIXED_RANGES := 80000400-80800000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

$(TARGET).elf: $(OBJS) $(BUILD)/n64_syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/n64_syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/n64_syms.txt: $(LAYOUT) layout2readelf.py
	@mkdir -p $(BUILD)
	python3 layout2readelf.py $< > $@

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

$(BUILD)/n64_syms.ld: $(OBJS) $(BUILD)/n64_syms.txt $(ROOT)/wii/gga/gen_n64_syms.py
	@$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	@$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 $(ROOT)/wii/gga/gen_n64_syms.py $(BUILD)/n64_syms.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt > $@

# N64 code addresses -> Wii functions (turok2_stubs.c writes the branches).
$(BUILD)/code_table.c: $(GAME_OBJS) gen_code_table.py $(LAYOUT)
	@$(NM) --defined-only $(GAME_OBJS) | awk 'NF==3' > $(BUILD)/game_funcs.txt
	python3 gen_code_table.py $(LAYOUT) $(BUILD)/game_funcs.txt > $@

$(BUILD)/rt/code_table.o: $(BUILD)/code_table.c
	@mkdir -p $(dir $@)
	@$(CC) $(MACHDEP) -O2 -w -c $< -o $@

include ../narrow.mk

# Each file goes through the decomp's hostify.py first (MIPS register pins,
# empty asm barriers and the VM text section dropped). Explicit section
# markers are stripped after preprocessing, so that -fdata-sections gives
# every variable a section of its own for gen_layout.py.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@) $(dir $(BUILD)/host/$*)
	@echo CC $*.c
	@python3 $(DECOMP)/port/tools/hostify.py $< $(BUILD)/host/$*.c
	@cd $(DECOMP) && { echo '#line 1 "$(abspath $(BUILD))/host/$*.c"'; python3 $(abspath ../tools/shift_count.py) $(abspath $(BUILD))/host/$*.c - | \
	  $(NARROW) - -; } | \
	  $(CC) $(N64_CFLAGS) $(GAME_DEBUG) -I$(dir $*) -MMD -MF $(abspath $(BUILD))/game/$*.d -MT $(abspath $@) \
	  -E -x c - | \
	  sed -E 's/__attribute__ ?\(\(section ?\("\.[a-z_.]+"\)\)\)//g' | \
	  $(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -x cpp-output -c - -o $(abspath $@)

$(BUILD)/ultra/%.o: $(ULTRALIB)/src/%.c
	@mkdir -p $(dir $@)
	@echo CC ultra/$*.c
	@$(CC) $(N64_CFLAGS) -I$(ULTRALIB)/src/$(dir $*) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/turok2_stubs.o: turok2_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC turok2_stubs.c
	@$(CC) $(N64_CFLAGS) -Wall -I$(RT) -I$(DECOMP)/port/assets -c $< -o $@

# The decomp's C RNC unpacker (port/assets, CC0): the game's is assembly.
$(BUILD)/rt/rnc.o: $(DECOMP)/port/assets/rnc.c
	@mkdir -p $(dir $@)
	@echo CC rnc.c
	@$(CC) -O2 -Wall $(MACHDEP) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/turok2
	@cp $(TARGET).dol dist/n64wii/turok2/boot.dol
	@printf "Put your own Turok 2: Seeds of Evil (USA) ROM here, named turok2.z64 (big-endian .z64).\n" > dist/n64wii/turok2/README.txt
	@$(PUT_META) dist/n64wii/turok2/meta.xml
	@echo packaged dist/

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
-include $(GAME_OBJS:%.o=%.d)
$(RT_OBJS) $(WII_OBJS): Makefile
