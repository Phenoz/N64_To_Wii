# BattleTanx -> Wii (native) build. Work in progress (NOTES.md).
#
#   source ../../toolchain/env.sh && make
#
# Prerequisite: ../../bt1-decomp (the decomp's checkout) and the user's ROM
# (data_addrs.py checks the data units' variables against it). The decomp
# itself need not be built: it has no linked ELF; addresses come from its
# configuration (gen_syms.py).

ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/bt1-decomp
ROM     ?= $(ROOT)/BattleTanx (USA).z64
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := bt1-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)

SHELL   := /bin/bash
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# The N64 image (0x80071000-0x80400000) sits below the Wii program.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

N64_DEFS := -D_LANGUAGE_C -DTARGET_N64 -DTARGET_WII -DF3DEX_GBI -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DNDEBUG -D_FINALROM
N64_INCS := -I$(DECOMP)/include -I$(DECOMP)/src/libultra/include -I$(DECOMP)/src/libultra/include/PR -I$(DECOMP)/src/libultra
# gnu89: the decomp is GCC 2.7 C (implicit int, old-style definitions).
# -fno-aggressive-loop-optimizations: decomp structs end in arrays used past
# their declared size, which GCC would take to bound the loops over them
# (Global Assault's lights, wii/bt2/NOTES.md).
N64_BASE := -g -O2 -std=gnu89 -fno-strict-aliasing -fno-aggressive-loop-optimizations -fno-common -fwrapv -w -fsigned-char \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS)
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_J \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file under src/code. libultra: the runtime replaces the
# OS and the synthesizer; the sequence and sound players, banks, events and
# the gu maths are built from the decomp.
GAME_SRCS := $(shell cd $(DECOMP) && find src/code -name '*.c' | LC_ALL=C sort)
ULTRA_KEEP := al_bank_file al_cents2ratio al_copy al_csp_play al_csp_set_bank al_csp_set_seq al_csp_set_vol al_csp_stop \
              al_event al_seq al_seqplayer al_seqp_loop al_sndp_allocate al_sndp_deallocate al_sndp_get_state al_sndplayer \
              al_sndp_play al_sndp_set_fx_mix al_sndp_set_pitch al_sndp_set_priority al_sndp_set_sound al_sndp_set_vol \
              al_sndp_stop gu_cosf gu_look_at gu_mtx gu_mtx_ident gu_mtx_l2f gu_perspective gu_sinf ldiv ll
# The Controller Pak's file system is libultra's own; the runtime's
# contpak.c replaces the block reads and writes and the plug check under it.
PAK_KEEP := os_cont_pfs os_cont_crc os_pfs_allocate_file os_pfs_checker os_pfs_delete_file os_pfs_file_state \
            os_pfs_free_blocks os_pfs_init_pak os_pfs_read_write_file os_pfs_repair_id os_pfs_search_file
GAME_SRCS += $(ULTRA_KEEP:%=src/libultra/%.c) $(PAK_KEEP:%=src/libultra/%.c)
GAME_OBJS := $(GAME_SRCS:%.c=$(BUILD)/game/%.o)

RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt/bt1_stubs.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o
WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"bt1"' $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# The scheduler's retrace count: the test clock (game.conf).
TICK_ADDR := 0x8014e2b8
RT_DEFS := -DN64RT_GAME_ENTRY=bt1_entry -DN64RT_AUDIO_CLASSIC -DN64RT_TICK_ADDR=$(TICK_ADDR)

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm -lc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/bt1
	@cp $(TARGET).dol dist/n64wii/bt1/boot.dol
	@printf 'Put your own BattleTanx (USA) ROM here, named bt1.z64 (big-endian .z64).\n' > dist/n64wii/bt1/README.txt
	@$(PUT_META) dist/n64wii/bt1/meta.xml
	@echo packaged dist/

# The variables the Wii objects define go to their N64 addresses (the code
# segment's data and the BSS); the program goes above.
N64_FIXED_RANGES := 80071000-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

# Two links: the first finds which N64 functions exist on the Wii (for the
# trampoline table), the second has the table.
$(TARGET).elf: $(OBJS) $(BUILD)/syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/tramp.o bt1.ld
	$(CC) $(LDFLAGS) $(OBJS) $(BUILD)/layout.o $(BUILD)/tramp.o bt1.ld $(BUILD)/syms.ld -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/data_syms.txt: data_addrs.py
	@mkdir -p $(BUILD)
	python3 data_addrs.py $(DECOMP) "$(ROM)" $(abspath $(BUILD))/data $(CC) $(N64_BASE) $(N64_INCS) $(N64_DEFS) > $@

$(BUILD)/syms.ld $(BUILD)/n64_syms.txt $(BUILD)/tramp.c &: $(OBJS) gen_syms.py $(BUILD)/data_syms.txt
	$(NM) -u $(OBJS) | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(BUILD)/undefined.txt
	$(NM) -g --defined-only $(OBJS) | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(BUILD)/defined.txt
	python3 gen_syms.py $(DECOMP)/config/us/recomp_function_boundaries.toml $(BUILD)/data_syms.txt \
	  $(BUILD)/undefined.txt $(BUILD)/defined.txt $(BUILD)/n64_syms.txt $(BUILD)/syms.ld $(BUILD)/tramp.c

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
	@sed -E 's/__asm__ ?\("\$$[a-z0-9]+"\)//g' $< | \
	  python3 $(abspath ../tools/shift_count.py) - - | \
	  $(NARROW) - - | \
	  $(CC) $(N64_CFLAGS) $(if $(STACKCHECK),-fstack-protector-all) -I$(dir $<) -fdata-sections -mno-sdata \
	  -x c -c - -o $(abspath $@)

$(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o: $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(BUILD)/rt/bt1_stubs.o: bt1_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC bt1_stubs.c
	@$(CC) $(RT_CFLAGS) -Wall -I$(RT) -I$(DEVKITPRO)/libogc/include -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
$(RT_OBJS) $(WII_OBJS): Makefile
