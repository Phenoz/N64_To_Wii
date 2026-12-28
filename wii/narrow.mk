# Included by a game's Makefile, after GAME_SRCS and before the rule for the
# game's own files: which calls tools/narrow_calls.py cuts 8- and 16-bit
# results and arguments down for. $(NARROW) is the command, up to the file to
# read and the one to write (- for a pipe). IDO's callers leave results as
# they come (game.conf, ido=yes).
$(BUILD)/narrow.tsv: ../tools/narrow_calls.py $(addprefix $(DECOMP)/,$(GAME_SRCS))
	@mkdir -p $(dir $@)
	@cd $(DECOMP) && python3 $(abspath ../tools/narrow_calls.py) index $(abspath $@) $(GAME_SRCS)
NARROW = python3 $(abspath ../tools/narrow_calls.py) rewrite $(if $(filter ido=yes,$(shell cat game.conf)),--ido) $(abspath $(BUILD)/narrow.tsv) $*.c
