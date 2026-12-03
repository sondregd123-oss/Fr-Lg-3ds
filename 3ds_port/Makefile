# Nintendo 3DS build of pokefirered.
#
# Run from 3ds_port/ inside a bootstrapped tree (python tools/bootstrap.py),
# where the decompilation is the parent directory and its tools and generated
# headers are built (`make tools generated` there).
#
#   make            pokefirered_3ds.3dsx, with the script and song bundles in RomFS
#   make objs       compile and assemble everything the link takes
#   make -k objs    keep going past errors, to see them all
#   make verify     tests that run on the PC
#   make clean
#
# Game translation units are the decompilation's C sources, built for the
# ARM11 with -DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE -DMODERN=1; they see
# compat/ and include/, never libctru. Bridge units (src/, game side) are
# built the same way. Native units (src/, libctru side) use libctru and never
# see game headers. The two sides meet in include/3ds_platform.h. Everything
# builds in ARM state: GCC has no Thumb-1 hard-float ABI on ARMv6K, and libctru
# is hard-float.
#
# Adapted from Emerald 3DS's 3ds_port/Makefile and full.mk (Zallax and
# contributors, https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
# Changes: pokefirered's version defines (FIRERED, REVISION, ENGLISH); game
# data stays linked in, so INCBIN is expanded by preproc as on the GBA (no
# __INTELLISENSE__ stubs, asset index, map loader or data pack); no voxel,
# locale or Citro3D units; devkitARM's own 3dsx link.

.SUFFIXES:
# The game compile is a preprocessor pipeline; without pipefail a failing first
# stage leaves a truncated object behind and only the link notices.
SHELL := bash
.SHELLFLAGS := -o pipefail -c
.DEFAULT_GOAL := all

DEVKITPRO ?= /opt/devkitpro
DEVKITARM ?= $(DEVKITPRO)/devkitARM
CTRULIB := $(DEVKITPRO)/libctru
CC := $(DEVKITARM)/bin/arm-none-eabi-gcc
THREEDSXTOOL := $(DEVKITPRO)/tools/bin/3dsxtool$(if $(filter Windows_NT,$(OS)),.exe,)

ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS := $(ARCH) -O2 -g -std=gnu99 -Wall -Wextra -Werror -ffunction-sections -fdata-sections

ROOT := ..
EXESUFFIX := $(if $(filter Windows_NT,$(OS)),.exe,)
PREPROC := $(abspath $(ROOT)/tools/preproc/preproc$(EXESUFFIX))

GAME_VERSION  ?= FIRERED
GAME_REVISION ?= 0
GAME_LANGUAGE ?= ENGLISH

# Game translation units. INCBIN is expanded into the data by preproc, as for
# the GBA ROM, so the graphics are linked in.
GAMEFLAGS := -DPORTABLE -DPLATFORM_3DS -D__3DS__ -DMODERN=1 -DUBFIX -DPORT_BRIDGE
GAMEFLAGS += -D$(GAME_VERSION) -DREVISION=$(GAME_REVISION) -D$(GAME_LANGUAGE)
GAMEFLAGS += -Wno-trigraphs
# The compile runs from the decompilation root (preproc resolves charmap and
# include paths there), so every search path is absolute.
GAMEFLAGS += -iquote $(abspath compat) -iquote $(abspath include) -iquote $(abspath $(ROOT)/include)
GAMEFLAGS += -iquote $(abspath $(ROOT)/include/constants) -iquote $(abspath $(ROOT))
GAMECFLAGS := $(filter-out -Werror,$(CFLAGS)) -fsigned-char -fno-strict-aliasing
# The GBA's compilers round every struct up to 4 bytes (-mabi=apcs-gnu); the 3DS
# ABI does not. The game counts on it (it steps through 8-byte animation
# commands that would be 6 bytes), and the save file is made of these structs.
# GCC calls the option deprecated but has no other; the game and the bridge share
# no such struct with libctru. The bridge checks the sizes when it is compiled.
GAMECFLAGS += -mstructure-size-boundary=32
GAMECFLAGS += -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration

GAME_C_SRCS := $(wildcard $(ROOT)/src/*.c $(ROOT)/src/*/*.c)
GAME_C_SRCS := $(foreach s,$(GAME_C_SRCS),$(if $(findstring .inc.c,$(s)),,$(s)))
# GBA-only programs: the berry-fix link program (the bridge provides its entry
# point), and the GBA debug printer, whose Thumb assembly does not build in ARM
# state (the bridge provides no-op AGBPrintInit/AGBAssert).
GBA_ONLY_C := $(ROOT)/src/berry_fix_program.c $(ROOT)/src/isagbprn.c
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
PORT_HEADERS := $(wildcard include/*.h compat/*.h src/*.h src/*.inc src/*.bin)

# Bridge units: the port's own files that live on the game side of the
# boundary (game flags and headers, C library only, no libctru).
BRIDGE_SRCS := src/3ds_script_loader.c src/3ds_game_bridge.c src/3ds_save.c src/3ds_test.c src/3ds_bottom.c src/3ds_wide.c src/3ds_extras.c
BRIDGE_OBJS := $(patsubst src/%.c,build/bridge/%.o,$(BRIDGE_SRCS))

# Native units: libctru, -Werror, no game headers.
NATIVE_SRCS := src/main_3ds.c src/3ds_audio.c src/3ds_ppu.c src/3ds_fault.c
NATIVE_OBJS := $(patsubst src/%.c,build/native/%.o,$(NATIVE_SRCS))
NATIVE_CFLAGS := $(CFLAGS) -D__3DS__ -I$(CTRULIB)/include -iquote include

TARGET := pokefirered_3ds
# The picture is most of a frame's work. Tile rows are read as words.
build/native/3ds_ppu.o: NATIVE_CFLAGS += -O3 -fno-strict-aliasing

# A soft reset puts every variable between game_begin.o and game_end.o back as
# at start-up, so the order matters here. bios.c stays outside: it holds the
# save's mirror, and the bridge resets the rest of it.
RESET_OBJS := $(filter-out build/root/src/platform/bios.o,$(GAME_C_OBJS))
LINK_OBJS := build/game_begin.o $(RESET_OBJS) build/game_end.o build/root/src/platform/bios.o $(BRIDGE_OBJS) $(NATIVE_OBJS) $(LINKED_DATA_OBJS) $(BUNDLE_OBJS)
# The script keep table is referenced by nothing in the executable; -u makes it
# a root for --gc-sections, so the handlers the scripts call stay linked.
LDFLAGS := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(TARGET).map -Wl,--gc-sections \
	-Wl,-u,__ctr_script_keep -L$(CTRULIB)/lib
LIBS := -lctru -lm

.PHONY: all objs data clean verify
all: $(TARGET).3dsx
objs: $(GAME_C_OBJS) $(BRIDGE_OBJS) $(NATIVE_OBJS) data

$(TARGET).elf: $(LINK_OBJS)
	"$(CC)" $(LDFLAGS) $(LINK_OBJS) $(LIBS) -o $@

# The payloads need the linked addresses (ctr_bundle.py --bundle).
build/romfs.stamp: $(TARGET).elf $(SCRIPT_DATA_OBJS) $(GAME_SONG_OBJS) scripts/ctr_bundle.py \
		scripts/gen_script_bundle.py scripts/gen_sound_bundle.py
	DEVKITARM="$(DEVKITARM)" "$(PYTHON)" scripts/gen_script_bundle.py --port-dir . --bundle --elf $(TARGET).elf
	DEVKITARM="$(DEVKITARM)" "$(PYTHON)" scripts/gen_sound_bundle.py --port-dir . --bundle --elf $(TARGET).elf
	@touch $@

# The Homebrew Launcher's title and icon; 3dsxtool requires one with RomFS.
# devkitPro's default icon until the port has its own.
APP_TITLE := FireRed 3DS
APP_DESCRIPTION := Native 3DS port of pret/pokefirered
APP_AUTHOR := pokefirered-3ds contributors
APP_ICON := $(CTRULIB)/default_icon.png
SMDHTOOL := $(DEVKITPRO)/tools/bin/smdhtool$(if $(filter Windows_NT,$(OS)),.exe,)

build/$(TARGET).smdh: Makefile
	@mkdir -p $(dir $@)
	"$(SMDHTOOL)" --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" "$(APP_ICON)" $@

$(TARGET).3dsx: $(TARGET).elf build/romfs.stamp build/$(TARGET).smdh
	"$(THREEDSXTOOL)" $(TARGET).elf $@ --smdh=build/$(TARGET).smdh --romfs=romfs

build/native/%.o: src/%.c Makefile $(PORT_HEADERS)
	@mkdir -p $(dir $@)
	"$(CC)" $(NATIVE_CFLAGS) -c -o $@ $<

build/bridge/%.o: src/%.c Makefile $(PORT_HEADERS)
	@mkdir -p $(dir $@)
	"$(CC)" $(GAMEFLAGS) $(GAMECFLAGS) -c -o $@ $<
# What the link takes from the data: the linked data objects and the regions
# reserved for the bundled ones.
data: $(LINKED_DATA_OBJS) $(BUNDLE_OBJS)

build/3ds_script_blob.s build/3ds_script_keep.s &: $(SCRIPT_DATA_OBJS) scripts/gen_script_bundle.py scripts/ctr_bundle.py
	DEVKITARM="$(DEVKITARM)" "$(PYTHON)" scripts/gen_script_bundle.py --port-dir . --blob

build/3ds_song_blob.s: $(GAME_SONG_OBJS) scripts/gen_sound_bundle.py scripts/ctr_bundle.py
	DEVKITARM="$(DEVKITARM)" "$(PYTHON)" scripts/gen_sound_bundle.py --port-dir . --blob

build/game_%.o: src/game_%.s
	@mkdir -p $(dir $@)
	"$(AS)" $(ASFLAGS) -o $@ $<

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

# Tests that run on the PC, with its own compiler.
HOST_CC ?= gcc
verify:
	@mkdir -p build
	"$(HOST_CC)" -O2 -Wall -Wextra -Werror -std=gnu99 -fno-strict-aliasing -iquote include \
		tests/ppu_test.c src/3ds_ppu.c -o build/ppu_test$(EXESUFFIX)
	build/ppu_test$(EXESUFFIX)
	"$(HOST_CC)" -O2 -Wall -Wextra -Werror -std=gnu99 -iquote include 		tests/fault_test.c src/3ds_fault.c -o build/fault_test$(EXESUFFIX)
	build/fault_test$(EXESUFFIX)

clean:
	rm -rf build romfs $(TARGET).elf $(TARGET).3dsx $(TARGET).map
