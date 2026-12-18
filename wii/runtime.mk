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

# Every object depends on this file, which changes only when the version
# does: switching versions rebuilds everything instead of mixing the two.
RT_STAMP := $(BUILD)/runtime.txt
$(shell mkdir -p $(BUILD) && [ "$$(cat $(RT_STAMP) 2>/dev/null)" = "$(RT_VERSION)" ] || echo "$(RT_VERSION)" > $(RT_STAMP))
