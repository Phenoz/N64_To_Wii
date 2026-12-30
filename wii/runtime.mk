# Which version of the shared runtime (wii/n64rt) a game builds with.
# Included by each game's Makefile after ROOT and BUILD are set; sets RT.
#
# A game whose game.conf has a line "runtime=<git tag>" (e.g. runtime=n64rt-1)
# builds with the runtime as it was at that tag, so later work on the runtime
# for other games cannot change it. Without the line it builds with the
# current wii/n64rt (a game still being ported).
#
#   make RT_CURRENT=1 ...      build a pinned game with the current runtime,
#                              to try it before moving its pin (works through
#                              wii/tools/run-tests.sh too: RT_CURRENT=1 in the
#                              environment)
#
# Moving a game to a newer runtime: its full test suite passes with
# RT_CURRENT=1, then tag the runtime (git tag n64rt-<n>) if that version has
# no tag yet, and change the game's runtime= line. See PORTING.md.

# A file whose rule fails is removed: left half written (or empty), the next
# make took it for finished, and BattleTanx built without its data after a first
# try without the ROM.
.DELETE_ON_ERROR:

RT_VERSION := $(if $(RT_CURRENT),,$(shell sed -n 's/^runtime=//p' game.conf 2>/dev/null))
ifeq ($(RT_VERSION),)
RT_VERSION := current
RT := $(ROOT)/wii/n64rt
else ifneq ($(wildcard $(ROOT)/wii/runtimes/$(RT_VERSION)/plat.h),)
# A copy of the tagged runtime shipped in the tree: the public repository has
# its own history without the tags (wii/tools/export-public.py), and a zip
# download has no git at all.
RT := $(ROOT)/wii/runtimes/$(RT_VERSION)
else
# The tagged runtime, unpacked once from git into wii/build/runtime/<tag>.
RT := $(ROOT)/wii/build/runtime/$(RT_VERSION)
$(shell [ -f $(RT)/plat.h ] || { rm -rf $(RT) $(RT).tmp && mkdir -p $(RT).tmp && \
  git -C $(ROOT) archive $(RT_VERSION) wii/n64rt | tar -x -C $(RT).tmp && \
  mv $(RT).tmp/wii/n64rt $(RT); rm -rf $(RT).tmp; })
ifeq ($(wildcard $(RT)/plat.h),)
$(error runtime $(RT_VERSION) (game.conf) not found: this needs a git clone with its tags (git fetch --tags))
endif
endif

# For the games' own code: sinf, cosf and the like are the functions the game
# brings (libultra's), not the C library's. Without this GCC works a constant
# angle out itself and turns sinf(a) and cosf(a) into one call of the C
# library's sincosf, whose results are not quite the N64's: an object turned by
# 270 degrees stood a hair off, a guard slid along its other side, and from
# there on nothing was as in the original.
N64_OWN_MATH := $(addprefix -fno-builtin-,sinf cosf tanf asinf acosf atanf atan2f sincosf expf logf powf \
                  sin cos tan asin acos atan atan2 sincos exp log pow)

# Every object depends on this file, which changes only when the version (or
# the options above) does: switching rebuilds everything instead of mixing.
RT_STAMP := $(BUILD)/runtime.txt
RT_STAMP_TEXT := $(RT_VERSION) $(words $(N64_OWN_MATH))
$(shell mkdir -p $(BUILD) && [ "$$(cat $(RT_STAMP) 2>/dev/null)" = "$(RT_STAMP_TEXT)" ] || echo "$(RT_STAMP_TEXT)" > $(RT_STAMP))

# The game's sources do not say which headers they include: a header of the
# decomp or of the game's folder newer than the last switch rebuilds
# everything too (a fix in a header once reached only half the files).
$(shell [ -z "$$(find $(DECOMP)/include $(DECOMP)/src -name '*.h' -newer $(RT_STAMP) -print -quit 2>/dev/null; \
  find . -maxdepth 1 -name '*.h' -newer $(RT_STAMP) -print -quit)" ] || touch $(RT_STAMP))

# The Makefiles don't name the header the two sound libraries include.
$(shell for o in $(BUILD)/rt*/audio_naudio.o $(BUILD)/rt*/audio_abi.o; do \
  if [ -f "$$o" ] && [ $(RT)/ai_fifo.h -nt "$$o" ]; then rm -f "$$o"; fi; done)

# Which build of the project this is (wii/version.txt, one date for all games,
# changed with every release): in each game's settings menu and reports, and in
# its meta.xml, where the launcher reads it. A new one recompiles only the file
# that shows it.
N64WII_VERSION := $(shell cat $(ROOT)/wii/version.txt)
WII_EXTRA += -DN64RT_VERSION='"$(N64WII_VERSION)"'
PUT_META = sed 's|<version>[^<]*</version>|<version>$(N64WII_VERSION)</version>|' package/meta.xml >
$(shell [ "$$(cat $(BUILD)/version.txt 2>/dev/null)" = "$(N64WII_VERSION)" ] || echo "$(N64WII_VERSION)" > $(BUILD)/version.txt)
$(BUILD)/rt/plat_wii.o $(BUILD)/rt-test/plat_wii.o: $(BUILD)/version.txt
.DEFAULT_GOAL := all
