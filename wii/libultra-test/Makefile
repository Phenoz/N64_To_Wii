# Self-test for the libultra layer (wii/n64rt/shim_libultra.c): a tiny
# stand-in game, run in Dolphin with  ../run-headless.sh libultra-test.elf 20
# It needs any N64 ROM the platform accepts on the SD card (it reads the
# header); it uses the Harvest Moon 64 folder.
#
#   source ../../toolchain/env.sh && make
ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: run `source ../../toolchain/env.sh` first)
endif

ROOT   := $(abspath ../..)
RT     := $(ROOT)/wii/n64rt
ULTRA  := $(ROOT)/hm64-decomp/lib/libultra/include
CC     := powerpc-eabi-gcc
MACHDEP := -mrvl -mcpu=750 -meabi -mhard-float
N64_CFLAGS := -g -O2 -std=gnu89 -funsigned-char -fno-strict-aliasing -Wall -Wno-unused $(MACHDEP) \
              -D_LANGUAGE_C -D_MIPS_SZLONG=32 -D_MIPS_SZINT=32 -DF3DEX_GBI_2 -DNDEBUG \
              -DN64RT_GAME_ENTRY=selftest_entry -I$(ULTRA) -I$(ULTRA)/PR -I$(RT)
WII_CFLAGS := -g -O2 -Wall -DN64RT_SCREENSHOTS $(MACHDEP) -I$(DEVKITPRO)/libogc/include -I$(RT)
LDFLAGS := -g $(MACHDEP) -Wl,--section-start,.init=0x80400000 -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lwiiuse -lbte -lfat -logc -lm

N64_OBJS := build/selftest.o build/shim_libultra.o build/gfx_f3dex2.o
WII_OBJS := build/plat_wii.o build/gfx_gx.o

libultra-test.elf: $(N64_OBJS) $(WII_OBJS)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

build/selftest.o: selftest.c $(RT)/plat.h
	@mkdir -p build
	$(CC) $(N64_CFLAGS) -c $< -o $@
build/shim_libultra.o build/gfx_f3dex2.o: build/%.o: $(RT)/%.c $(RT)/plat.h $(RT)/gfx.h
	@mkdir -p build
	$(CC) $(N64_CFLAGS) -c $< -o $@
$(WII_OBJS): build/%.o: $(RT)/%.c $(RT)/plat.h
	@mkdir -p build
	$(CC) $(WII_CFLAGS) -c $< -o $@
