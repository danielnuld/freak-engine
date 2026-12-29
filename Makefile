# libfreak.a: the engine. Needs ps2dev (ps2sdk and gsKit); docs/BUILDING.md has the details.
PS2DEV ?= /usr/local/ps2dev
PS2SDK ?= $(PS2DEV)/ps2sdk
GSKIT  ?= $(PS2DEV)/gsKit
OUT    ?= out

CC := $(PS2DEV)/ee/bin/mips64r5900el-ps2-elf-gcc
AR := $(PS2DEV)/ee/bin/mips64r5900el-ps2-elf-ar

CFLAGS := -D_EE -std=gnu11 -O2 -G0 -ffast-math -Wall -Wextra -Wno-unused-parameter -Wno-old-style-declaration $(STRICT) \
          -DFREAK_IRX_DIR='"$(PS2SDK)/iop/irx"' -Iinclude -Isrc \
          -isystem $(PS2SDK)/ee/include -isystem $(PS2SDK)/common/include -isystem $(GSKIT)/include
OBJECTS := $(patsubst src/%.c,$(OUT)/%.o,$(wildcard src/*.c))

all: $(OUT)/libfreak.a

$(OUT)/libfreak.a: $(OBJECTS)
	rm -f $@
	$(AR) rcs $@ $^

$(OUT)/%.o: src/%.c $(wildcard include/freak/*.h src/*.h) | $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT):
	mkdir -p $@

example: all
	$(MAKE) -C examples/hello

check:
	tests/run.sh

clean:
	rm -rf $(OUT) examples/hello/out

.PHONY: all example check clean
