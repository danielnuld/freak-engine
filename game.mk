# game.mk: what a game's Makefile includes after setting
#   FREAK    path to this folder
#   GAME     name of the ELF, without extension
#   SOURCES  its .c files
#   ASSETS   files that must exist before compiling (optional)
#   GAME_FLAGS, LIBS  extra options (optional)
PS2DEV ?= /usr/local/ps2dev
PS2SDK ?= $(PS2DEV)/ps2sdk
GSKIT  ?= $(PS2DEV)/gsKit
OUT    ?= out

CC := $(PS2DEV)/ee/bin/mips64r5900el-ps2-elf-gcc

GAME_CFLAGS := -D_EE -std=gnu11 -O2 -G0 -ffast-math -Wall -I$(FREAK)/include -I. -I$(OUT) \
               -isystem $(PS2SDK)/ee/include -isystem $(PS2SDK)/common/include $(GAME_FLAGS)
GAME_LIBS   := -L$(FREAK)/out -lfreak -L$(GSKIT)/lib -lgskit -ldmakit -L$(PS2SDK)/ee/lib \
               -ldebug -laudsrv -lpatches -lmc -lpadx -lcdvd -lm $(LIBS)
OBJECTS     := $(SOURCES:%.c=$(OUT)/%.o)

$(OUT)/$(GAME).elf: $(OBJECTS) $(FREAK)/out/libfreak.a
	$(CC) -T$(PS2SDK)/ee/startup/linkfile -O2 -o $@ $(OBJECTS) $(GAME_LIBS) -Wl,-zmax-page-size=128 -s

$(OUT)/%.o: %.c $(ASSETS) $(wildcard *.h)
	mkdir -p $(dir $@)
	$(CC) $(GAME_CFLAGS) -c $< -o $@
