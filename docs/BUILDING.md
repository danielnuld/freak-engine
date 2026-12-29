# Building

## What you need

- [ps2dev](https://github.com/ps2dev/ps2dev), with ps2sdk and gsKit. The Makefiles look for it in `/usr/local/ps2dev`; set
  `PS2DEV` if yours is somewhere else (and `PS2SDK` or `GSKIT` if they are not inside it).
- GNU make 4.3 or newer, bash and Python 3. Pillow only if you use `tools/texture.py` from the command line.
- `mkisofs` and `isoinfo` (genisoimage or cdrtools) to make an ISO.
- For the checks: gcc and clang-format.

On Windows use WSL.

## Targets

| Command | Result |
|---|---|
| `make` | `out/libfreak.a` |
| `make example` | also `examples/hello/out/hello.elf` and `hello.iso` |
| `make check` | host tests: a few seconds, no console |
| `tools/check.sh` | formatting, tests and a clean build. Run it before every commit |
| `tools/assemble_vu1.sh` | `src/skin_program.h`, after changing `src/skin.vsm` |

## Assets

| Tool | From | To |
|---|---|---|
| `tools/texture.py` | an image with power-of-two sides | `.tex`, for `fk_texture_from` |
| `tools/skinmesh.py` | a JSON with vertices, bones and triangles | `.skin`, for `fk_skin_mesh_from` |
| `tools/soundbank.py` | 16-bit mono WAV files | a bank for `fk_audio_init` and a header with their numbers |
| `tools/saveicon.py` | a mesh and a 128x128 image | the `.icn` and `icon.sys` of the saves |
| `tools/make_iso.sh` | an ELF | an ISO that boots it |

The first four can be imported too, to build assets from code: `examples/hello/make_assets.py` does that.

## Running

- **PCSX2**: open the ELF or the ISO. PCSX2 forgives things the console does not; see "What the emulator hides" in
  [ARCHITECTURE.md](ARCHITECTURE.md).
- **Console**: launch the ELF from your usual loader, or the ISO from one that supports disc images.
