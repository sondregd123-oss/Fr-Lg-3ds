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

# Game data and songs: the GBA's assembly, assembled for the ARM11 with the same
# preprocessing as the root Makefile. `.4byte`/`.2byte` become `.int`/`.short`,
# as in Emerald 3DS.
AS := $(DEVKITARM)/bin/arm-none-eabi-as
CPPTOOL := $(DEVKITARM)/bin/arm-none-eabi-cpp
SCANINC := $(abspath $(ROOT)/tools/scaninc/scaninc$(EXESUFFIX))
ASFLAGS := -mcpu=mpcore --defsym MODERN=1 --defsym PORTABLE=1 --defsym UBFIX=1
ASFLAGS += --defsym $(GAME_VERSION)=1 --defsym REVISION=$(GAME_REVISION) --defsym $(GAME_LANGUAGE)=1
ASM_PSEUDO_OP_CONV := sed -e 's/\.4byte/\.int/g;s/\.2byte/\.short/g'

GAME_DATA_SRCS := $(wildcard $(ROOT)/data/*.s)
# GBA-only link programs (the multiboot images the GBA sends to other systems).
GBA_ONLY_DATA := $(ROOT)/data/multiboot_berry_glitch_fix.s $(ROOT)/data/multiboot_ereader.s \
	$(ROOT)/data/multiboot_pokemon_colosseum.s
GAME_DATA_SRCS := $(filter-out $(GBA_ONLY_DATA),$(GAME_DATA_SRCS))
GAME_DATA_OBJS := $(patsubst $(ROOT)/%.s,build/root/%.o,$(GAME_DATA_SRCS))
# FireRed's songs are all generated from MIDI by the root Makefile (mid2agb).
GAME_SONG_SRCS := $(wildcard $(ROOT)/sound/songs/midi/*.s)
GAME_SONG_OBJS := $(patsubst $(ROOT)/%.s,build/root/%.o,$(GAME_SONG_SRCS))

# Script bytecode and song data carry 32-bit pointers at unaligned offsets,
# which 3dsxtool refuses to relocate. Those objects are assembled but not
# linked: the executable reserves a region of the same size with every symbol
# at its real offset (build/3ds_*_blob.s), and src/3ds_script_loader.c fills it
# from RomFS at start-up (scripts/ctr_bundle.py has the details).
SCRIPT_DATA_OBJS := $(patsubst %,build/root/data/%.o,battle_ai_scripts battle_anim_scripts \
	battle_scripts_1 battle_scripts_2 event_scripts field_effect_scripts mystery_event_msg)
LINKED_DATA_OBJS := $(filter-out $(SCRIPT_DATA_OBJS),$(GAME_DATA_OBJS))
BUNDLE_OBJS := build/3ds_script_blob.o build/3ds_script_keep.o build/3ds_song_blob.o
PYTHON ?= python

# Bridge units: the port's own files that live on the game side of the
# boundary (game flags and headers, C library only, no libctru).
BRIDGE_SRCS := src/3ds_script_loader.c
BRIDGE_OBJS := $(patsubst src/%.c,build/bridge/%.o,$(BRIDGE_SRCS))

.PHONY: objs data clean
objs: $(GAME_C_OBJS) $(BRIDGE_OBJS) data

build/bridge/%.o: src/%.c Makefile
	@mkdir -p $(dir $@)
	"$(CC)" $(GAMEFLAGS) $(GAMECFLAGS) -c -o $@ $<
# What the link takes from the data: the linked data objects and the regions
# reserved for the bundled ones.
data: $(LINKED_DATA_OBJS) $(BUNDLE_OBJS)

build/3ds_script_blob.s build/3ds_script_keep.s &: $(SCRIPT_DATA_OBJS) scripts/gen_script_bundle.py scripts/ctr_bundle.py
	DEVKITARM="$(DEVKITARM)" "$(PYTHON)" scripts/gen_script_bundle.py --port-dir . --blob

build/3ds_song_blob.s: $(GAME_SONG_OBJS) scripts/gen_sound_bundle.py scripts/ctr_bundle.py
	DEVKITARM="$(DEVKITARM)" "$(PYTHON)" scripts/gen_sound_bundle.py --port-dir . --blob

build/%.o: build/%.s
	"$(AS)" $(ASFLAGS) -o $@ $<

# Mystery Event's script data sits in .rodata; renamed, it joins the script
# bundle (the object is not linked).
build/root/data/mystery_event_msg.o: $(ROOT)/data/mystery_event_msg.s Makefile
	@mkdir -p $(dir $@)
	cd $(ROOT) && "$(PREPROC)" data/mystery_event_msg.s charmap.txt | "$(CPPTOOL)" $(DATA_CPPFLAGS) - \
		| "$(PREPROC)" -ie data/mystery_event_msg.s charmap.txt | $(ASM_PSEUDO_OP_CONV) \
		| "$(AS)" $(ASFLAGS) -o $(CURDIR)/$@
	"$(DEVKITARM)/bin/arm-none-eabi-objcopy" --rename-section .rodata=script_data $@

build/root/%.o: $(ROOT)/%.c Makefile
	@mkdir -p $(dir $@)
	cd $(ROOT) && "$(CC)" $(GAMEFLAGS) $(GAMECFLAGS) -E -x c $(patsubst $(ROOT)/%,%,$<) \
		| "$(PREPROC)" -i $(patsubst $(ROOT)/%,%,$<) charmap.txt \
		| "$(CC)" $(GAMEFLAGS) $(GAMECFLAGS) -x c -c -o $(CURDIR)/$@ -

# The map data is preprocessed as the root Makefile's map_data_rules.mk does.
DATA_CPPFLAGS := -I include
build/root/data/maps.o build/root/data/map_events.o: DATA_CPPFLAGS := -I include -nostdinc -undef -Wno-unicode

build/root/data/%.o: $(ROOT)/data/%.s Makefile
	@mkdir -p $(dir $@)
	cd $(ROOT) && "$(PREPROC)" data/$*.s charmap.txt | "$(CPPTOOL)" $(DATA_CPPFLAGS) - \
		| "$(PREPROC)" -ie data/$*.s charmap.txt | $(ASM_PSEUDO_OP_CONV) \
		| "$(AS)" $(ASFLAGS) -o $(CURDIR)/$@

build/root/sound/songs/midi/%.o: $(ROOT)/sound/songs/midi/%.s Makefile
	@mkdir -p $(dir $@)
	$(ASM_PSEUDO_OP_CONV) $< | "$(AS)" $(ASFLAGS) -I$(ROOT)/sound -o $@

clean:
	rm -rf build
