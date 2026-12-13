# Bake the level files (levels/*.json, made in docs/editor/) into source/levels_data.c BEFORE anything compiles.
# It runs when make reads this file, so the generated C always matches the level files; a bad level stops the build
# and says which file and what is wrong. Without python3 or the script (a bare copy of this folder) the committed
# levels_data.c is used as it is.
LEVELS_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
LEVEL_BAKER ?= $(firstword $(wildcard $(LEVELS_DIR)../scripts/bake_levels.py $(LEVELS_DIR)../christmas/scripts/bake_levels.py))
ifneq ($(LEVEL_BAKER),)
LEVEL_BAKE_RC := $(shell python3 $(LEVEL_BAKER) --project $(LEVELS_DIR) >&2; echo $$?)
ifneq ($(LEVEL_BAKE_RC),0)
$(error The levels did not bake: see the message above)
endif
endif
