# A small scene that uses the whole engine. make -C ../.. example
FREAK   := ../..
GAME    := hello
SOURCES := main.c
ASSETS  := out/ground.tex out/body.tex out/body.skin out/sounds.bin out/jelly.icn out/icon.sys

all: out/hello.elf out/hello.iso

include $(FREAK)/game.mk

$(ASSETS) &: make_assets.py $(wildcard $(FREAK)/tools/*.py)
	mkdir -p out
	python3 make_assets.py out

out/hello.iso: out/hello.elf
	$(FREAK)/tools/make_iso.sh $< $@ FREK_000.01 HELLO

.PHONY: all
