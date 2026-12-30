# BattleTanx: Global Assault -> Wii (native) build. Work in progress (NOTES.md).
# Built as BattleTanx is (wii/bt1): see its Makefile and NOTES.md.
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../bt2-decomp (the decomp's checkout) and the user's ROM
# (data_addrs.py checks the data units' variables against it). The decomp
# itself need not be built: it has no linked ELF; addresses come from its
# configuration (gen_syms.py).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

.DEFAULT_GOAL := all
ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/bt2-decomp
ROM     ?= $(ROOT)/BattleTanx - Global Assault (USA).z64
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := bt2-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80071000-0x80400000) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

N64_DEFS := -D_LANGUAGE_C -DTARGET_N64 -DTARGET_WII -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DNDEBUG -D_FINALROM
N64_INCS := -I$(DECOMP)/include -I$(DECOMP)/src/libultra/include -I$(DECOMP)/src/libultra -I$(DECOMP)/src/code/include \
            -I$(DECOMP)/src/n_audio -I$(DECOMP)/src/libmus
# The decomp calls the graphics microcode gspF3DEX_fifo*; it is F3DEX2 ("F3DEX fifo 2.07"),
# which the runtime takes the name gspF3DEX_fifoTextStart to mean F3DEX 1.x.
N64_DEFS += -DgspF3DEX_fifoTextStart=bt2_ucode_text -DgspF3DEX_fifoDataStart=bt2_ucode_data
# gnu89: the decomp is GCC 2.7 C (implicit int, old-style definitions).
# -fno-aggressive-loop-optimizations: structs end in one-element arrays used
# for more (LightSet's areas[1]); GCC took the loop over them to run at most
# once and the intro lost its directional lights (NOTES.md).
N64_BASE := -g -O2 -std=gnu89 -fno-strict-aliasing -fno-common -fwrapv -w -fsigned-char \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) -fno-aggressive-loop-optimizations $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_J \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file under src/code and libmus (the music driver).
# libultra: the runtime replaces the OS; the gu maths, the printf core and
# the Controller Pak's file system (on the runtime's contpak.c) are built from
# the decomp. n_audio: the runtime's synthesizer replaces the voice mixer;
# the decomp's player-facing calls stay.
# The units the decomp's own build compiles (config/us/splat.yaml): src/code
# also holds older copies of some functions (unknown/), superseded there.
GAME_SRCS := $(shell sed -nE 's/^ *- \[0x[0-9A-Fa-f]+, c, ((code|libmus)\/[^],]+)\].*/src\/\1.c/p' $(DECOMP)/config/us/splat.yaml | LC_ALL=C sort -u)
ULTRA_KEEP := cosf sinf gu_look_at gu_mtx gu_normalize gu_perspective gu_rotate ldiv ll sched
PAK_KEEP := os_cont_pfs os_cont_crc os_pfs_allocate_file os_pfs_checker os_pfs_delete_file os_pfs_file_state \
            os_pfs_find_file os_pfs_free_blocks os_pfs_get_id_copy os_pfs_init_pak os_pfs_read_write_file
NAUDIO_KEEP := 80101D10_n_alinit
GAME_SRCS += $(ULTRA_KEEP:%=src/libultra/%.c) $(PAK_KEEP:%=src/libultra/%.c) $(NAUDIO_KEEP:%=src/n_audio/%.c)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

# Calls whose declaration disagrees with the definition about float
# arguments (gen_float_wrappers.py): a wrapper per call site that converts,
# and -D<function>=<wrapper> for the files that make such calls.
-include $(BUILD)/wrappers.mk
$(BUILD)/wrappers.mk $(BUILD)/wrappers.c &: gen_float_wrappers.py
	@mkdir -p $(BUILD)
	cd $(DECOMP) && python3 $(CURDIR)/gen_float_wrappers.py $(DECOMP) $(CURDIR)/$(BUILD)/wrappers.c \
	  $(CURDIR)/$(BUILD)/wrappers.mk $(BUILD) $(CC) -w $(N64_INCS) $(N64_DEFS) -- $(GAME_SRCS)
$(BUILD)/wrappers.o: $(BUILD)/wrappers.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
GAME_OBJS += $(BUILD)/wrappers.o

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/bt2_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"bt2"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The scheduler's retrace count (the scheduler at D_80222930, its count at
# +0x1E8, as BattleTanx's): the test clock (game.conf).
TICK_ADDR := 0x80222b18
RT_DEFS := -DN64RT_GAME_ENTRY=bt2_entry -DN64RT_AUDIO_CLASSIC -DN64RT_FX_CHUNK=184 $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/bt2
	@cp $(TARGET).dol dist/n64wii/bt2/boot.dol
	@printf 'Put your own BattleTanx: Global Assault (USA) ROM here, named bt2.z64 (big-endian .z64).\n' > dist/n64wii/bt2/README.txt
	@$(PUT_META) dist/n64wii/bt2/meta.xml
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses (the code
# segment's data and the BSS); the program goes above.
N64_FIXED_RANGES := 80071000-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

# Two links: the first finds which N64 functions exist on the Wii (for the
# trampoline table), the second has the table.
$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o bt2.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o bt2.ld $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/data_syms.txt: data_addrs.py
	@mkdir -p $(BUILD)
	python3 data_addrs.py $(DECOMP) "$(ROM)" $(abspath $(BUILD))/data $(CC) $(N64_BASE) $(N64_INCS) $(N64_DEFS) > $@

$(BUILD)/syms.ld $(BUILD)/n64_syms.txt $(BUILD)/tramp.c &: $(OBJS) ../bt1/gen_syms.py gen_aliases.py $(BUILD)/data_syms.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_aliases.py $(DECOMP) $(BUILD)/undefined.txt $(BUILD)/defined.txt $(GAME_OBJS) > $(BUILD)/aliases.txt
	python3 ../bt1/gen_syms.py $(DECOMP)/config/us/recomp_function_boundaries.toml $(BUILD)/data_syms.txt \
	  $(BUILD)/undefined.txt $(BUILD)/defined.txt $(BUILD)/n64_syms.txt $(BUILD)/syms.ld $(BUILD)/tramp.c $(BUILD)/aliases.txt

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(GAME_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(GAME_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/layout.o: $(BUILD)/layout.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@
$(BUILD)/tramp.o: $(BUILD)/tramp.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

include ../narrow.mk

# MIPS register pinning (`register s32 i __asm__("$3")`, there to match the
# original allocation) is stripped; NOTES.md lists the files where two
# variables share a register.
# (shift_count.py: shift counts past 31, as MIPS reads them)
$(BUILD)/game/%.o: $(DECOMP)/%.c ../tools/shift_count.py ../tools/narrow_calls.py $(BUILD)/narrow.tsv
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@sed -E 's/(__asm__|asm) ?\("\$$[a-z0-9]+"\)//g' $< | \
	  python3 $(abspath ../tools/shift_count.py) - - | \
	  $(NARROW) - - | \
	  $(CC) $(N64_CFLAGS) $(WRAPDEFS) $(if $(STACKCHECK),-fstack-protector-all) -I$(dir $<) -fdata-sections -mno-sdata \
	  -x c -c - -o $(abspath $@)

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/bt2_stubs.o: bt2_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC bt2_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
