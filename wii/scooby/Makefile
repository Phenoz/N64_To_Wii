# Scooby-Doo! Classic Creep Capers -> Wii (native) build.
#
#   source ../../toolchain/env.sh && make
#
# Needs ../../scooby-decomp with its CPU build of the 1.1 cartridge done once
# (python3 matching/build.py setup, then cpu --revision 1.1: no ROM needed):
# its ELF gives every name's N64 address. The game's data comes from the ROM
# when it starts (scooby_stubs.c).
ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT    := $(abspath ../..)
DECOMP  := $(ROOT)/scooby-decomp
N64_ELF := $(DECOMP)/build/matching/us1.1/cpu/cpu.elf
BUILD   := build$(if $(STACKCHECK),-stackcheck)
include $(ROOT)/wii/runtime.mk
ULTRALIB := $(ROOT)/toolchain/ultralib
ifeq ($(SHOTS),1)
VARIANT := -test
WII_EXTRA += -DN64RT_SCREENSHOTS
endif
TARGET  := scooby-wii$(VARIANT)$(if $(STACKCHECK),-stackcheck)
# What is made from the list of linked objects, which differ between the
# release and the test build.
LNK     := $(BUILD)/link$(VARIANT)
$(shell mkdir -p $(LNK))

SHELL   := /bin/bash
.DEFAULT_GOAL := all
.SHELLFLAGS := -o pipefail -c

CC      := powerpc-eabi-gcc
NM      := powerpc-eabi-nm
# A 4 MB game: the Wii program sits above the N64 RAM.
LINK_BASE := 0x80400000
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float

# REVISION: the 1.1 cartridge.
N64_DEFS := -DTARGET_WII -DREVISION=11
N64_INCS := -I$(DECOMP)/matching/include
# GCC 2.7.2's C: plain char is signed on MIPS.
N64_BASE := -g -O2 -std=gnu89 -fsigned-char -fno-strict-aliasing -fno-aggressive-loop-optimizations \
            -fno-common -fwrapv -w \
            -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration \
            -Wno-error=return-mismatch -Wno-error=implicit-int \
            -ftrivial-auto-var-init=zero -ffp-contract=off $(N64_OWN_MATH) $(MACHDEP)
N64_CFLAGS := $(N64_BASE) $(N64_INCS) $(N64_DEFS) -include $(CURDIR)/os_names.h
RT_CFLAGS := $(N64_BASE) -I$(ULTRALIB)/include -I$(ULTRALIB)/include/PR -I$(ULTRALIB)/include/compiler/gcc \
             -D_LANGUAGE_C -D_FINALROM -DNDEBUG -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DBUILD_VERSION=VERSION_K \
             -DF3DEX_GBI_2 -DTARGET_WII

# Game code: every C file of the decomp but its copies of libultra, n_audio and
# libaudio's synthesizer, which are the runtime's (os_names.h). Kept of them:
# the Controller Pak's file system, and n_audio's own heap and frame sizes.
# Left out as well: what scooby_stubs.c does another way, and two functions that
# write to a development cartridge.
PAK_DROP := pfs_read_block pfs_write_block pfs_status pfs_pack_status pfs_unpack_status pfs_detect_devices \
            pak_address_crc pak_page_crc
MIXER_KEEP := allocate_mixer_bytes fill_mixer_bytes move_mixer_bytes mixer_heap mixer_heap_usage reset_mixer_heap \
              choose_audio_frame configure_audio_frames
GAME_DROP := $(PAK_DROP:%=matching/src/os_pak/%.c) matching/src/library/format_to_string.c \
             $(addprefix matching/src/resources/,resource_store_cart_word.c resource_store_cart_range.c) \
             $(addprefix matching/src/audio_driver/,allocate_bus_delay.c allocate_effect_state.c audio_callback_address.c \
               bind_audio_table.c find_sample_page.c initialize_effect_engine.c initialize_mixer_channels.c \
               largest_audio_first_field.c largest_audio_second_field.c load_delay_preset.c resolve_sample_address.c \
               run_audio_task.c select_effect_preset.c subscribe_audio_worker.c wait_for_audio_frame.c)
GAME_SRCS := $(filter-out $(GAME_DROP),$(shell cd $(DECOMP) && find matching/src matching/data -name '*.c' \
               -not -path '*/src/os_[a-oq-z]*/*' -not -path '*/src/synthesizer/*' -not -path '*/src/mixer/*' | LC_ALL=C sort)) \
             $(MIXER_KEEP:%=matching/src/mixer/%.c)
GAME_OBJS := $(GAME_SRCS:matching/%.c=$(BUILD)/game/%.o)
# The five tables with functions' addresses: the only variables the decomp
# gives a value (matching/src defines functions only).
DATA_OBJS := $(filter $(BUILD)/game/data/%,$(GAME_OBJS))
RT_OBJS  := $(BUILD)/rt/shim_libultra.o $(BUILD)/rt/gfx_f3dex2.o $(BUILD)/rt/audio_naudio.o $(BUILD)/rt/contpak.o \
            $(BUILD)/rt$(VARIANT)/scooby_stubs.o $(BUILD)/game/scooby_math.o
WII_OBJS := $(BUILD)/rt$(VARIANT)/plat_wii.o $(BUILD)/rt$(VARIANT)/gfx_gx.o $(BUILD)/rt$(VARIANT)/dolboot.o \
            $(BUILD)/rt$(VARIANT)/sdmount.o

WII_CFLAGS = -g -O2 -Wall $(WII_EXTRA) -DN64RT_GAME='"scooby"' -DN64RT_PADS_EVERY_RETRACE $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
# gFrameBufferIndex, which changes with every picture the game hands over
# (game.conf).
TICK_ADDR := 0x800BAF80
# N64RT_CONT_EVENT_ONLY: the game gives the SI event the queue it reads the
# controllers with. N64RT_FX_CHUNK: n_audio mixes 184 samples at a time.
# N64RT_EDGE_REF: the palm leaves and fir trees have soft edges, which the RDP
# draws from an alpha of 32; cut at the usual 128 the leaves had holes.
RT_DEFS := -DN64RT_GAME_ENTRY=scooby_entry -DN64RT_AUDIO_CLASSIC -DN64RT_GAME_FX -DN64RT_FX_CHUNK=184 \
           -DN64RT_CONT_EVENT_ONLY -DN64RT_VI_SIZE -DN64RT_EDGE_REF=32 $(if $(TICK_ADDR),-DN64RT_TICK_ADDR=$(TICK_ADDR))

LDFLAGS := -g $(MACHDEP) -Wl,-Map,$(BUILD)/$(TARGET).map -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

OBJS := $(GAME_OBJS) $(RT_OBJS) $(WII_OBJS)

.PHONY: all objs package clean
all: $(TARGET).elf
objs: $(GAME_OBJS)

package: $(TARGET).elf
	@[ "$(SHOTS)" != 1 ] || { echo "package: use the normal build (without SHOTS=1)"; exit 1; }
	@rm -rf dist && mkdir -p dist/n64wii/scooby
	@cp $(TARGET).dol dist/n64wii/scooby/boot.dol
	@printf "Put your own Scooby-Doo! Classic Creep Capers (USA) (Rev 1) ROM here, named scooby.z64 (big-endian .z64).\n" > dist/n64wii/scooby/README.txt
	@cp package/meta.xml dist/n64wii/scooby/
	@echo packaged dist/

N64_FIXED_RANGES := 80003400-80400000
LDSCRIPTS := $(DEVKITPPC)/powerpc-eabi/lib

$(TARGET).elf: $(OBJS) $(LNK)/n64_syms.ld $(BUILD)/layout.ld $(BUILD)/layout.o $(BUILD)/scooby_data.o scooby.ld
	$(CC) $(LDFLAGS) @$(LNK)/objects.txt $(BUILD)/layout.o $(BUILD)/scooby_data.o $(LNK)/n64_syms.ld scooby.ld \
	  -specs=$(BUILD)/layout.specs $(LIBS) -o $@
	elf2dol $@ $(TARGET).dol

$(BUILD)/n64_syms.txt: $(N64_ELF)
	@mkdir -p $(BUILD)
	mips-linux-gnu-readelf -s -W $< > $@

$(BUILD)/layout.ld $(BUILD)/layout.c &: $(DATA_OBJS) $(RT)/gen_layout.py $(BUILD)/n64_syms.txt
	python3 $(RT)/gen_layout.py $(BUILD)/n64_syms.txt $(BUILD)/layout.ld $(BUILD)/layout.c $(N64_FIXED_RANGES) \
	  $(LINK_BASE) $(LDSCRIPTS)/rvl.ld $(LDSCRIPTS)/libogc_common.ld $(DATA_OBJS)
	@printf '*link_start_rvl:\n-T $(abspath $(BUILD))/layout.ld\n\n' > $(BUILD)/layout.specs

$(BUILD)/scooby_data.c: ../ddgq/gen_data.py $(BUILD)/layout.ld
	python3 $< $(BUILD)/layout.ld scooby_data > $@

$(BUILD)/layout.o $(BUILD)/scooby_data.o: $(BUILD)/%.o: $(BUILD)/%.c
	@$(CC) $(MACHDEP) -O2 -c $< -o $@

# (Too many objects for a command line.)
$(LNK)/n64_syms.ld: $(OBJS) $(BUILD)/n64_syms.txt $(ROOT)/wii/gga/gen_n64_syms.py
	@mkdir -p $(LNK)
	$(file >$(LNK)/objects.txt,$(OBJS))
	@$(NM) -u @$(LNK)/objects.txt | awk 'NF==2{print $$2}' | LC_ALL=C sort -u > $(LNK)/undefined.txt
	@$(NM) -g --defined-only @$(LNK)/objects.txt | awk 'NF==3{print $$3}' | LC_ALL=C sort -u > $(LNK)/defined.txt
	python3 $(ROOT)/wii/gga/gen_n64_syms.py $(BUILD)/n64_syms.txt $(LNK)/undefined.txt $(LNK)/defined.txt | \
	  grep -v 'PROVIDE(gVideoStandard ' > $@

# (shift_count.py: shift counts past 31, as MIPS reads them; most files shift
# nothing)
$(BUILD)/game/%.o: $(DECOMP)/matching/%.c ../tools/shift_count.py os_names.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@cd $(DECOMP) && { echo '#line 1 "$(DECOMP)/matching/$*.c"'; \
	  if grep -qE '<<|>>' matching/$*.c; then python3 $(abspath ../tools/shift_count.py) matching/$*.c -; else cat matching/$*.c; fi; } | \
	  $(CC) $(N64_CFLAGS) $(GAME_DEBUG) -I$(DECOMP)/matching/$(dir $*) -MMD -MF $(abspath $(BUILD))/game/$*.d -MT $@ \
	  -fdata-sections -mno-sdata -x c -c - -o $(abspath $@)

# The C for the decomp's assembly: compiled as the game's own.
$(BUILD)/game/scooby_math.o: scooby_math.c os_names.h
	@mkdir -p $(dir $@)
	@echo CC scooby_math.c
	@$(CC) $(N64_CFLAGS) -Wall -fdata-sections -mno-sdata -c $< -o $@

$(BUILD)/rt$(VARIANT)/scooby_stubs.o: scooby_stubs.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC scooby_stubs.c
	@$(CC) $(RT_CFLAGS) $(WII_EXTRA) $(RT_EXTRA) -Wall -I$(RT) -c $< -o $@

RT_ONLY := $(filter-out %/scooby_stubs.o %/scooby_math.o,$(RT_OBJS))
$(RT_ONLY): $(BUILD)/rt/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(RT_CFLAGS) $(RT_EXTRA) -Wall $(RT_DEFS) -I$(RT) -c $< -o $@

$(WII_OBJS): $(BUILD)/rt$(VARIANT)/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p $(dir $@)
	@echo CC $*.c
	@$(CC) $(WII_CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.dol dist

$(OBJS): $(RT_STAMP)
-include $(GAME_OBJS:%.o=%.d)
$(RT_OBJS) $(WII_OBJS): Makefile
