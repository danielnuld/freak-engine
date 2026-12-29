#!/bin/bash
# Everything a change has to pass: formatting, host tests, and a clean build of the library and the example.
set -e
cd "$(dirname "$0")/.."
clang-format --dry-run --Werror include/freak/*.h src/*.c src/gfx_internal.h src/packet.h tests/*.c examples/*/*.c
tests/run.sh
make -s clean
make -s STRICT=-Werror GAME_FLAGS=-Werror example
echo "all checks passed"
