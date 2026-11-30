# Nintendo 3DS build of pokefirered.
#
# Run from 3ds_port/ inside a bootstrapped tree (python tools/bootstrap.py),
# where the decompilation is the parent directory and its tools and generated
# headers are built (`make tools generated` there).
#
#   make            compile the game translation units (objs)
#   make objs       the same
#   make -k objs    keep going past errors, to see them all
#   make clean
#
# Game translation units are the decompilation's C sources, built for the
# ARM11 with -DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE -DMODERN=1; they see
# compat/ and never libctru. Native units (src/, still to come) use libctru
# and never see game headers. Everything builds in ARM state: GCC has no
# Thumb-1 hard-float ABI on ARMv6K, and libctru is hard-float.
#
# Adapted from Emerald 3DS's 3ds_port/Makefile and full.mk (Zallax and
# contributors, https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
# Changes: pokefirered's version defines (FIRERED, REVISION, ENGLISH); game
# data stays linked in (no asset stubs, map loader or data pack); no voxel,
# locale or bottom-screen units; linking is not wired up yet.

.SUFFIXES:
# The game compile is a preprocessor pipeline; without pipefail a failing first
# stage leaves a truncated object behind and only the link notices.
SHELL := bash
.SHELLFLAGS := -o pipefail -c
.DEFAULT_GOAL := objs

DEVKITPRO ?= /opt/devkitpro
DEVKITARM ?= $(DEVKITPRO)/devkitARM
CC := $(DEVKITARM)/bin/arm-none-eabi-gcc

ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS := $(ARCH) -O2 -g -std=gnu99 -Wall -Wextra -Werror -ffunction-sections -fdata-sections

ROOT := ..
EXESUFFIX := $(if $(filter Windows_NT,$(OS)),.exe,)
PREPROC := $(abspath $(ROOT)/tools/preproc/preproc$(EXESUFFIX))

GAME_VERSION  ?= FIRERED
GAME_REVISION ?= 0
GAME_LANGUAGE ?= ENGLISH

# Game translation units. __INTELLISENSE__ turns INCBIN into {0} stubs for now
# (include/global.h); the data they stand for is wired up with the link.
GAMEFLAGS := -DPORTABLE -DPLATFORM_3DS -D__3DS__ -DMODERN=1 -DUBFIX -D__INTELLISENSE__ -DPORT_BRIDGE
GAMEFLAGS += -D$(GAME_VERSION) -DREVISION=$(GAME_REVISION) -D$(GAME_LANGUAGE)
GAMEFLAGS += -Wno-trigraphs
# The compile runs from the decompilation root (preproc resolves charmap and
# include paths there), so every search path is absolute.
GAMEFLAGS += -iquote $(abspath compat) -iquote $(abspath $(ROOT)/include)
GAMEFLAGS += -iquote $(abspath $(ROOT)/include/constants) -iquote $(abspath $(ROOT))
GAMECFLAGS := $(filter-out -Werror,$(CFLAGS)) -fsigned-char -fno-strict-aliasing
GAMECFLAGS += -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration

GAME_C_SRCS := $(wildcard $(ROOT)/src/*.c $(ROOT)/src/*/*.c)
GAME_C_SRCS := $(foreach s,$(GAME_C_SRCS),$(if $(findstring .inc.c,$(s)),,$(s)))
# GBA-only programs: the berry-fix and e-Reader link programs and the mystery
# gift menu (the backend will provide their entry points), and the GBA debug
# printer, whose Thumb assembly does not build in ARM state (release builds
# compile its macros away).
GBA_ONLY_C := $(ROOT)/src/berry_fix_program.c $(ROOT)/src/ereader_screen.c $(ROOT)/src/mystery_gift_menu.c
GBA_ONLY_C += $(ROOT)/src/isagbprn.c
GAME_C_SRCS := $(filter-out $(GBA_ONLY_C),$(GAME_C_SRCS))
GAME_C_OBJS := $(patsubst $(ROOT)/%.c,build/root/%.o,$(GAME_C_SRCS))

.PHONY: objs clean
objs: $(GAME_C_OBJS)

build/root/%.o: $(ROOT)/%.c Makefile
	@mkdir -p $(dir $@)
	cd $(ROOT) && "$(CC)" $(GAMEFLAGS) $(GAMECFLAGS) -E -x c $(patsubst $(ROOT)/%,%,$<) \
		| "$(PREPROC)" -i $(patsubst $(ROOT)/%,%,$<) charmap.txt \
		| "$(CC)" $(GAMEFLAGS) $(GAMECFLAGS) -x c -c -o $(CURDIR)/$@ -

clean:
	rm -rf build
