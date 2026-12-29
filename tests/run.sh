#!/bin/bash
# Host tests: no console, no emulator, a few seconds.
set -e
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
for test in quality save; do
    gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter \
        -Itests/host -Iinclude -Isrc "tests/test_$test.c" -lm -o "$work/$test"
    "$work/$test"
done
python3 tests/test_tools.py
