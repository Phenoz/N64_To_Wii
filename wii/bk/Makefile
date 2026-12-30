# Banjo-Kazooie -> Wii (native) build. Work in progress.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../bk-decomp has been extracted and built once from the
# user's ROM (US 1.0); its ELF and map supply address symbols and the list
# of linked sources.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/bk-decomp
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
N64_ELF := $(DECOMP)/build/us.v10/banjo.us.v10.elf
N64_MAP := $(DECOMP)/build/us.v10/banjo.us.v10.map
ULTRALIB := $(DECOMP)/lib/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := bk-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
LINK_BASE := 0x80400000
TICK_ADDR := 0x80275618
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The decomp's own defines for US 1.0 (its Makefile), with the anti-tamper
# and anti-piracy checks off: they checksum the game's MIPS code, which the
# Wii build does not have.
N64_DEFS := -D_LANGUAGE_C -DTARGET_N64 -DTARGET_WII -D_FINALROM -DF3DEX_GBI -DVERSION=0 -DNDEBUG -DBUILD_VERSION=VERSION_I \
            -DBKDIFFS -DANTI_TAMPER=0 -DANTI_PIRACY=0 -DN_MICRO -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32
N64_INCS := -I$(DECOMP) -I$(DECOMP)/include -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/PRinternal \
            -I$(ULTRALIB)/include/compiler/gcc -I$(DECOMP)/include/n_audio/PR -I$(ULTRALIB)/src/audio
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size, which GCC would take to bound the loops over them
# (Global Assault's lights, wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu99 -funsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-tree-pta $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_I \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file the original links (its map file). libultra comes
# from the runtime, except the gu maths. Audio: the game's n_audio sequence
# players run on the runtime's synthesizer (audio_naudio.c, classic mode), not
# the game's own (n_synthesizer and the mixer pieces under it).
LINKED   := $(shell grep -oE 'build/us.v10/src/[^ ]+\.c\.o' $(N64_MAP) 2>/dev/null | awk '!s[$$0]++' | \
              sed -e 's|^build/us.v10/||' -e 's|\.o$$||')
NAUDIO_OUT := n_adpcm n_auxbus n_env n_envresample n_load n_mainbus n_resample n_reverb n_save n_synthesizer \
              n_synaddplayer n_synallocfx n_synallocvoice n_syndelete n_synfreevoice n_synsetfxmix n_synsetpan \
              n_synsetpitch n_synsetpriority n_synsetvol n_synstartvoice n_synstartvoiceparam n_synstopvoice n_drvrNew
# The boot code (cartridge reads, decompression of core1 with its own copy
# of the decompressor that core1 has too, the table of
# compressed overlays) is replaced by bk_entry.
GAME_SRCS := $(filter-out $(NAUDIO_OUT:%=src/core1/n_audio/%.c) src/boot/bk_boot_1050.c src/boot/overlaytable.c src/boot/rarezip.c src/boot/inflate.c,$(LINKED))
# libultra's sequence player pieces the game uses besides its own n_audio
# ones, and the gu maths.
ULTRA_AUDIO := copy event cents2ratio cspstop cspsetbank cspsetvol cspsettempo cspplay cspsetseq cspgettempo bnkf seq cseq
ULTRA_KEEP := gu/cosf gu/sinf gu/mtxutil gu/normalize gu/ortho gu/rotate gu/translate libc/ll $(ULTRA_AUDIO:%=audio/%)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o) $(ULTRA_KEEP:%=$(BUILD)/ultra/%.o) $(BUILD)/game/wii/bk_asm.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/bk_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"bk"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# N64RT_LINEAR_VOLUME: Rare's own volume rule (n_env.c). N64RT_FX_CHUNK: n_audio
# mixes 184 samples at a time.
RT_DEFS := -DN64RT_GAME_ENTRY=bk_entry -DN64RT_AUDIO_CLASSIC -DN64RT_LINEAR_VOLUME -DN64RT_FX_CHUNK=184 $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

# Variables at their N64 addresses: boot, core1 and core2 (code, data and
# bss) with the buffers below them. Not the level overlays, which all share
# 0x803863f0 up: the game loads one there at a time, so they keep ordinary
# Wii addresses (and bk_overlay_loaded gives them their initial data again).
N64_FIXED_RANGES := 80000400-803863f0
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

# Level overlays (src/<name>/): their variables are gathered per overlay
# (ovl_sections.py) so that bk_stubs.c can give them their initial values
# again each time the game loads the overlay, as the N64 does.
OVERLAYS := CC GV MMM TTC MM BGS RBB FP SM cutscenes lair fight CCW emptyLvl
$(foreach o,$(OVERLAYS),$(filter $(BUILD)/game/src/$(o)/%,$(GAME_OBJS))): ovl_sections.py

# MIPS register pinning and explicit section markers are stripped after
# preprocessing, so that -fdata-sections gives every variable a section of
# its own for gen_layout.py.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$*.c"'; python3 $(abspath ../tools/shift_count.py) $*.c -; } | \
	  $(CC) $(N64_CFLAGS) -I$(dir $*) -E -x c - | \
	  sed -E 's/__asm__ ?\("\$$?[a-z0-9]+"\)//g; s/__attribute__ ?\(\(section ?\("\.(bss|data)"\)\)\)//g' | \
	  python3 $(abspath ido_fixes.py) | \
	  $(CC) $(N64_CFLAGS) $(if $(STACKCHECK),-fstack-protector-all) -fdata-sections -mno-sdata -x cpp-output -c - \
	  -o $(abspath $@)
	@$(if $(filter $(OVERLAYS),$(word 2,$(subst /, ,$*))),python3 ovl_sections.py $@ $(word 2,$(subst /, ,$*)))

$(BUILD)/ultra/%.o: $(ULTRALIB)/src/%.c
	@mkdir -p $(dir $@)
	@echo CC ultra/$*.c
	@$(CC) $(N64_CFLAGS) -I$(ULTRALIB)/src/$(dir $*) -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/game/wii/%.o: %.c
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(N64_CFLAGS) -Wall -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/bk_stubs.o: bk_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC bk_stubs.c
	@$(CC) $(N64_CFLAGS) -Wall -I$(RT) -I$(DECOMP)/src/core1/n_audio -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/bk
	@cp $(TARGET).dol dist/n64wii/bk/boot.dol
	@printf 'Put your own Banjo-Kazooie (USA, 1.0) ROM here, named bk.z64 (big-endian .z64).\n' > dist/n64wii/bk/README.txt
	@$(PUT_META) dist/n64wii/bk/meta.xml
	@echo packaged dist/

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
