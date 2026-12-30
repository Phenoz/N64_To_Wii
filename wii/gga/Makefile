# Goemon's Great Adventure -> Wii (native) build. Work in progress.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../gga-decomp has been built once from the user's ROM
# (USA); its ELF and map supply address symbols and the list of linked
# sources.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/gga-decomp
BUILD   := build
include $(ROOT)/wii/runtime.mk
N64_ELF := $(DECOMP)/build/goemonsgreatadv.elf
N64_MAP := $(DECOMP)/build/goemonsgreatadv.map
ULTRALIB := $(DECOMP)/lib/ultralib
ZLIB    := $(DECOMP)/lib/zlib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := gga-wii$(VARIANT)

SHELL   := /bin/bash
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The game runs in 4 MB (no Expansion Pak): its heap is below 0x80342080,
# then the sound bank, depth buffer and frame buffers up to 0x80400000.
LINK_BASE := 0x80400000
TICK_ADDR := 0x800881e8
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The decomp's defines (canon-decompilation-tools/build_rom.py). AVOID_UB:
# the decomp's own fixes for calls that relied on leftover registers and
# reads past arrays, written to do what the original did.
N64_DEFS := -D_LANGUAGE_C -DTARGET_N64 -DTARGET_WII -D_FINALROM -DNDEBUG -DF3DEX_GBI_2 -DBUILD_VERSION=VERSION_I \
            -DAVOID_UB -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32
N64_INCS := -I$(DECOMP)/include -I$(DECOMP) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/PRinternal \
            -I$(ULTRALIB)/include/compiler/gcc -I$(ULTRALIB)/src/audio
# IDO's -signed: plain char is signed in the game's code.
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size, which GCC would take to bound the loops over them
# (Global Assault's lights, wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu99 -fsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-tree-pta $(MACHDEP)
# romdecode.c defines the calloc and free zlib uses: renamed, so as not to
# replace the C library's for the rest of the program.
ZALLOC := -Dcalloc=gga_calloc -Dfree=gga_free
# -fno-toplevel-reorder keeps a file's variables in the order they are written:
# the children pass &kodomoPinkAnims, one of three u32 in a row, as a table of
# three (tlb_0134.c); GCC laid them out backwards and the pink child's house
# crashed (tests/stages-houses-3.txt).
N64_CFLAGS := $(N64_BASE) -fno-toplevel-reorder $(N64_INCS) $(N64_DEFS) $(ZALLOC)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_I \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file the original links (its map file), main and the
# TLB-mapped overlays (src/tlb). libultra comes from the runtime, except the
# gu maths and the audio pieces the game's own sequencer uses on top of the
# runtime's synthesizer. zlib's inflate half, as the game links it (zlib's
# char is unsigned).
GAME_SRCS := $(shell grep -oE 'build/src/[^ ]+\.o' $(N64_MAP) 2>/dev/null | awk '!s[$$0]++' | \
               sed -e 's|^build/||' -e 's|\.o$$|.c|' | grep -v '^src/rsp')
GAME_SRCS := $(foreach s,$(GAME_SRCS),$(if $(wildcard $(DECOMP)/$(s)),$(s)))
ZLIB_KEEP := adler32 infblock infcodes inffast inflate inftrees infutil zutil
# libultra's Controller Pak file system (the game saves only there): the
# runtime's contpak.c supplies the block reads and writes under it.
PAK_KEEP := contpfs crc pfsallocatefile pfschecker pfsdeletefile pfsfilestate pfsfreeblocks pfsinitpak pfsnumfiles \
            pfsreadwritefile pfsrepairid pfssearchfile pfsselectbank
GU_KEEP := align cosf lookat lookathil lookatref mtxcatf mtxutil normalize ortho perspective position rotate \
           scale sinf translate
ULTRA_KEEP := $(GU_KEEP:%=gu/%) audio/bnkf audio/copy libc/ll \
              $(PAK_KEEP:%=io/%)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o) $(ULTRA_KEEP:%=$(BUILD)/ultra/%.o) $(ZLIB_KEEP:%=$(BUILD)/zlib/%.o)

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/gga_stubs.o $(BUILD)/rt/ovl_table.o $(BUILD)/rt/func_table.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"gga"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
RT_DEFS := -DN64RT_GAME_ENTRY=gga_entry -DN64RT_AUDIO_CLASSIC -DN64RT_RAM_SIZE=0x400000 -DN64RT_LAST_PICTURE \
           $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

# Variables at their N64 addresses: main (code, data, bss), overlay 6 (the
# only one at 0x800C7B10), the heap and the buffers up to 0x80400000. Not
# overlays 8-10, which share 0x801738A0 up, nor the TLB overlays (0x08000000):
# those keep ordinary Wii addresses.
N64_FIXED_RANGES := 80000400-801738a0,801ba8a0-80400000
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
	@mips-linux-gnu-readelf -s -W $(N64_ELF) > $(BUILD)/n64_syms.txt
	@$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	@$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_n64_syms.py $(BUILD)/n64_syms.txt $(BUILD)/undefined.txt $(BUILD)/defined.txt > $@

# Code overlays: 8-10 share 0x801738A0 (their sources, from the map), and
# the TLB overlays src/tlb/tlb_NNNN_*.c (file NNNN). Their variables are
# gathered per overlay (ovl_sections.py) so that gga_stubs.c can give them
# their initial values again each time the game loads the overlay's file.
ovl_srcs = $(shell awk '/^\.ovl_$(1) /{s=1;next} /^\.[a-z]/{s=0} s && /build\/src\/[^ ]+\.o/{match($$0,/build\/src\/[^ ()]+\.o/); print substr($$0,RSTART+6,RLENGTH-8)".c"}' $(N64_MAP) 2>/dev/null | LC_ALL=C sort -u)
OVL_0008 := $(call ovl_srcs,0008)
OVL_0009 := $(call ovl_srcs,0009)
OVL_0010 := $(call ovl_srcs,0010)
tlb_num = $(firstword $(subst _, ,$(basename $(subst src/tlb/tlb_,,$(1)))))
TLB_OVLS := $(sort $(foreach s,$(filter src/tlb/%,$(GAME_SRCS)),$(call tlb_num,$(s))))
ovl_of = $(or $(if $(filter $(1),$(OVL_0008)),0008),$(if $(filter $(1),$(OVL_0009)),0009),$(if $(filter $(1),$(OVL_0010)),0010),$(if $(filter src/tlb/%,$(1)),$(call tlb_num,$(1))))

$(BUILD)/ovl_table.c: Makefile
	@mkdir -p $(dir $@)
	@python3 gen_ovl_table.py 0008 0009 0010 $(TLB_OVLS) > $@

$(BUILD)/rt/ovl_table.o: $(BUILD)/ovl_table.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

# N64 function addresses -> Wii functions, for calls through addresses read
# from data (scenario.c's command 11).
$(BUILD)/func_table.c: $(GAME_OBJS) gen_func_table.py $(N64_ELF)
	@mips-linux-gnu-readelf -S -W $(N64_ELF) > $(BUILD)/n64_sections.txt
	@mips-linux-gnu-readelf -s -W $(N64_ELF) > $(BUILD)/n64_funcs.txt
	@$(NM) -g --defined-only $(GAME_OBJS) | awk 'NF==3 && ($$2=="T"||$$2=="t"){print $$3}' | LC_ALL=C sort -u > $(BUILD)/game_funcs.txt
	python3 gen_func_table.py $(BUILD)/n64_sections.txt $(BUILD)/n64_funcs.txt $(BUILD)/game_funcs.txt > $@

$(BUILD)/rt/func_table.o: $(BUILD)/func_table.c
	@$(CC) $(MACHDEP) -O2 -w -c $< -o $@

# Variables that exist only through the TLB on the N64 (tlb_vars.py).
$(GAME_SRCS:%.c=$(BUILD)/game/%.o): tlb_vars.py tlb_vars.txt ovl_sections.py

# The game's main is the N64 entry (main.c); the Wii program has its own.
# GAME_DEBUG: extra flags for the game's code only, e.g. a force-included
# header that wraps a gbi.h macro to log where a bad pointer comes from.
# Explicit section markers are stripped after preprocessing, so that
# -fdata-sections gives every variable a section of its own for
# gen_layout.py.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$*.c"'; python3 $(abspath ../tools/shift_count.py) $*.c -; } | \
	  $(CC) $(N64_CFLAGS) $(GAME_DEBUG) -Dmain=gga_main -I$(dir $*) -E -x c - | \
	  sed -E 's/__asm__ ?\("\$$?[a-z0-9]+"\)//g; s/__attribute__ ?\(\(section ?\("\.(bss|data)"\)\)\)//g' | \
	  python3 $(abspath tlb_vars.py) $(abspath tlb_vars.txt) | \
	  $(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -x cpp-output -c - -o $(abspath $@)
	@$(if $(call ovl_of,$*.c),python3 ovl_sections.py $@ $(call ovl_of,$*.c))

$(BUILD)/ultra/%.o: $(ULTRALIB)/src/%.c
	@mkdir -p $(dir $@)
	@echo CC ultra/$*.c
	@$(CC) $(N64_CFLAGS) -I$(ULTRALIB)/src/$(dir $*) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/zlib/%.o: $(ZLIB)/%.c
	@mkdir -p $(dir $@)
	@echo CC zlib/$*.c
	@$(CC) $(N64_BASE) $(ZALLOC) -funsigned-char -I$(ZLIB) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/gga_stubs.o: gga_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC gga_stubs.c
	@$(CC) $(N64_CFLAGS) -Wall -I$(RT) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/gga
	@cp $(TARGET).dol dist/n64wii/gga/boot.dol
	@printf "Put your own Goemon's Great Adventure (USA) ROM here, named gga.z64 (big-endian .z64).\n" > dist/n64wii/gga/README.txt
	@$(PUT_META) dist/n64wii/gga/meta.xml
	@echo packaged dist/

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP) Makefile
$(RT_OBJS) $(WII_OBJS): Makefile
