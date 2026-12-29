# Contributing

## Code practices

- Guard clauses and early returns instead of nested conditions. Return the condition itself, and avoid double negations.
- Short functions, about 50 lines at most. If a block needs a title, it is a function.
- No magic numbers: an `enum` or a `#define` next to where it is used. Hardware bits may stay as numbers inside a function
  whose name says what they build.
- Public names are `fk_module_verb`, types `FkPascalCase`, constants `FK_UPPER_CASE`. Internal names have no prefix and stay
  `static` unless `gfx_internal.h` shares them.
- Comments say why, or what the hardware expects. The code says what. No commented-out code.
- Nothing about a particular game goes in here.
- A shortcut taken on purpose is marked `ponytail:` with its limit and the way out.

## Checks

`tools/check.sh` must end in `all checks passed`. Logic that can go wrong quietly leaves a test in `tests/`, on the PC and
without a console. Changes in drawing are looked at in the example, in the three video modes; say in the commit where you
tried them, and whether it was a real console.

`src/skin_program.h` is generated. Change `src/skin.vsm`, run `tools/assemble_vu1.sh` and commit both.

## Commits

In English, in the imperative, one topic each. The body explains why when the title is not enough.
