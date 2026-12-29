#!/bin/bash
# src/skin.vsm -> src/skin_program.h. Only needed after changing the microprogram.
set -e
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
"${PS2DEV:-/usr/local/ps2dev}/dvp/bin/dvp-as" src/skin.vsm -o "$work/skin.o"
python3 tools/vu1_header.py "$work/skin.o" src/skin_program.h
