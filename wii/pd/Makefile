# Perfect Dark -> Wii (native) build. Work in progress.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../pd-decomp has been extracted and built once from the
# user's ROM; its ELF supplies address symbols.

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/pd-decomp
ROMID   := ntsc-final
BUILD   := build
include $(ROOT)/wii/runtime.mk
N64_ELF := $(DECOMP)/build/$(ROMID)/stage1.elf
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
# Saves to the cartridge (a Controller Pak only for extras): controller 1
# starts with a Rumble Pak (plat_wii.c).
WII_EXTRA += -DN64RT_PAK_OPTIONAL
TARGET  := pd-wii$(VARIANT)

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# 8 MB of N64 RAM (the Expansion Pak) below the Wii program.
LINK_BASE := 0x80800000
# g_Vars.thisframestartt: the test clock (game.conf).
TICK_ADDR := 0x80099fd8
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# The game's own string and character functions (lib/str.c, rng): renamed,
# so that the Wii's C library (and libogc's file layer) keeps its own.
LIBC_RENAMES := $(foreach f,strtol strcat strcmp strcpy strncmp strncpy toupper isalpha isdigit isspace random,-D$(f)=pd_$(f))
# VERSION 2: NTSC final. No anti-piracy checks (they test the cartridge).
N64_DEFS := -D_LANGUAGE_C -D_FINALROM -DNDEBUG -DTARGET_N64 -DVERSION=2 -DMATCHING=0 -DPAL=0 -DPIRACYCHECKS=0 \
            -DROM_SIZE=32 $(LIBC_RENAMES) -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DAVOID_UB=1 -DTARGET_WII
N64_INCS := -I$(DECOMP)/include -I$(DECOMP)/include/PR -I$(DECOMP)/src/include -I$(DECOMP)/src/generated/$(ROMID) \
            -I$(DECOMP)/src/lib/ultra/audio
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size, which GCC would take to bound the loops over them
# (Global Assault's lights, wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu99 -funsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-tree-pta $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_J \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file the original links (its map file), less libultra
# (the runtime replaces it) except the gu maths. The decomp's C versions of
# its handwritten assembly are used (*_c.c); pd_asm.c has the rest.
LINKED   := $(shell grep -oE 'build/$(ROMID)/[^ ]+\.o' $(DECOMP)/build/$(ROMID)/pd.map 2>/dev/null | awk '!s[$$0]++' | \
              sed -e 's|^build/$(ROMID)/||' -e 's|\.o$$||')
GAME_SRCS := $(foreach o,$(LINKED),$(if $(wildcard $(DECOMP)/src/$(o).c),src/$(o).c))
# Segments the game reads from the ROM and indexes by their N64 link
# addresses (texture configs at 0x02000000, multiplayer configs, the firing
# range): not compiled, so their symbols keep their N64 values.
ROM_DATA := src/textureconfig.c src/mpconfigs.c src/firingrange.c
GAME_SRCS := $(filter-out src/lib/ultra/% src/assets/% src/files/% $(ROM_DATA),$(GAME_SRCS)) \
             $(filter src/lib/ultra/gu/% src/lib/ultra/audio/%,$(GAME_SRCS)) \
             src/lib/lib_2f490_c.c src/lib/modelasm_c.c src/lib/mtx_c.c
GAME_SRCS := $(sort $(GAME_SRCS) src/lib/rng_c.c)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o) $(BUILD)/game/wii/pd_asm.o $(BUILD)/game/wii/pd_mp3util.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_abi.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/pd_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"pd"' -DN64RT_RAM_SIZE=0x800000 $(MACHDEP) \
             -I$(DEVKITPRO)/libogc/include -I$(RT)
# The game's microcode does no near clipping (PORTING.md).
RT_DEFS := -DN64RT_GAME_ENTRY=boot -DN64RT_LAST_PICTURE -DN64RT_UCODE_NON -DN64RT_RAM_SIZE=0x800000 -DN64RT_EEPROM_16K $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

# Names the original's linker script makes aliases of (ld/pd.ld).
LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii \
           -Wl,--defsym=nbomb_create_storm_hack=nbomb_create_storm -Wl,--defsym=vi_get_height_hack=vi_get_height \
           -Wl,--defsym=getitle0f0155f0_hack=getitle0f0155f0
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

# SD card layout: copy dist/* to the card's root (with the launcher, wii/launcher),
# then add your own ROM as n64wii/pd/pd.z64.
package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/pd
	@cp $(TARGET).dol dist/n64wii/pd/boot.dol
	@cp package/icon.png dist/n64wii/pd/
	@$(PUT_META) dist/n64wii/pd/meta.xml
	@printf 'Put your own Perfect Dark (USA, Rev 1) ROM here, named pd.z64 (big-endian .z64).\n' > dist/n64wii/pd/README.txt
	@echo packaged dist/

# .data and .bss (lib and game) at their N64 addresses; the code was
# TLB-mapped on the N64 (0x70000000, 0x7f000000) and is ordinary Wii code.
N64_FIXED_RANGES := 80059fe0-800ad1c0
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

# MIPS register pinning and explicit .bss/.data section markers are stripped
# after preprocessing, so that -fdata-sections gives every variable a section
# of its own for gen_layout.py to place at its N64 address.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$*.c"'; python3 $(abspath ../tools/shift_count.py) $*.c -; } | \
	  $(CC) $(N64_CFLAGS) -I$(dir $*) -E -x c - | \
	  sed -E 's/__asm__ ?\("\$$?[a-z0-9]+"\)//g; s/__attribute__ ?\(\(section ?\("\.(bss|data)"\)\)\)//g' | \
	  $(CC) $(N64_CFLAGS) -fdata-sections -mno-sdata -x cpp-output -c - -o $(abspath $@)

$(BUILD)/game/wii/%.o: %.c
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(N64_CFLAGS) -I$(DECOMP)/src/lib/mp3 -Wall -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_abi.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/pd_stubs.o: pd_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC pd_stubs.c
	@$(CC) $(N64_CFLAGS) -Wall -I$(RT) -Ithird_party -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

# A different runtime version (runtime.mk) rebuilds everything. At the end:
# as the first rule it would become the default goal.
$(OBJS): $(RT_STAMP)

# The runtime's settings (tick address, RAM size) are in this Makefile.
$(RT_OBJS) $(WII_OBJS): Makefile
