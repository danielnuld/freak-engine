# Freak Engine

A small game engine for the PlayStation 2, in C. It is the part of [Soccer Freaks](https://github.com/danielnuld/soccer-freaks)
that knows nothing about football, taken out so that other games can use it.

![The example: a jelly figure on a chequered ground](docs/hello.png)

## What it does

- **Skinned characters on VU1.** A microprogram transforms, lights, outlines and shadows them. Two bones per vertex,
  fifteen bones per mesh, hard cartoon light in a single pass over the data.
- **Loose triangles on VU0.** Scenery, effects and anything built every frame, with proper clipping at the near plane and
  at the guard band.
- **480i, 480p and 720p.** At 480 lines it draws in 32 bits and shows a dithered copy. It notices when a loader forces the
  video mode and stays in the one that works.
- **Antialiasing** by a two-pass blend that needs no video memory of its own.
- **A governor** that measures EE, VU1 and GS together and tells the game to lower its detail *before* frames are lost.
- **Textures** of 4 and 8 bits with reduced copies, uploaded in order inside the drawing list.
- **2D**: rectangles, soft-edged polygons, images and a basic font over a virtual 640x448 screen.
- **Sound**: 128 effects and 9 looping tracks with smooth volumes, all resident in the SPU2. If the modules do not load,
  the game goes on in silence instead of hanging.
- **Memory card saves** in two alternating copies with a CRC. Pulling the card out or losing power never costs the saved
  game, and nothing waits for the card.
- **Pads** with DualShock 2 sticks and rumble.
- **Tools** in Python that turn images, meshes and WAV files into what the console reads, and a script that makes the ISO.

What it does not do: animation, physics, streaming from disc, or anything online. Those stay in each game.

## Try it

With [ps2dev](https://github.com/ps2dev/ps2dev) installed (details in [docs/BUILDING.md](docs/BUILDING.md)):

```sh
make example
```

That leaves `examples/hello/out/hello.elf` and `hello.iso`. Left stick moves, right stick turns the camera, cross jumps,
triangle changes the video mode and start saves the number of jumps.

## Use it in a game

```make
FREAK   := ../freak-engine
GAME    := mygame
SOURCES := main.c
include $(FREAK)/game.mk
```

```c
#include <freak/gfx.h>
#include <freak/system.h>

int main(int argc, char **argv)
{
    fk_system_init(argc, argv);
    fk_gfx_init();
    for (;;) {
        fk_frame_begin(FK_RGBA(96, 168, 214, 0x80));
        fk_text("HELLO", 40, 40, 32, FK_RGBA(255, 255, 255, 0x80));
        fk_frame_end();
    }
}
```

Each header in [include/freak](include/freak) documents its module. [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains
how a frame is built and why things are the way they are. [examples/hello/main.c](examples/hello/main.c) uses every module.

## Status

- The library and the example are checked in PCSX2: three video modes, pads, sound, saving and loading, and booting the
  ISO as a disc.
- The code it comes from runs on a real console, in 480i and 720p, inside Soccer Freaks. **This library itself has not
  been tried on a real console yet.**
- The API can still change. [CHANGELOG.md](CHANGELOG.md) says what did.

## Legal

MIT, see [LICENSE](LICENSE). A game built with it links [ps2sdk](https://github.com/ps2dev/ps2sdk) and
[gsKit](https://github.com/ps2dev/gsKit), and embeds ps2sdk's `audsrv.irx` and `libsd.irx`; each has its own licence.

This is an independent homebrew project. PlayStation and PlayStation 2 are trademarks of Sony Interactive Entertainment,
which has no relation with it. It contains no Sony code or SDK.

## Author

Daniel Noé, [youtube.com/@danielnuld](https://www.youtube.com/@danielnuld).
