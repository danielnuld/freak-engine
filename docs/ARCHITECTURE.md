# Architecture

```
game
 ├─ freak/system.h   start-up, frame time                 src/system.c
 ├─ freak/pad.h      controllers                          src/pad.c
 ├─ freak/audio.h    effects and loops                    src/audio.c
 ├─ freak/save.h     memory card                          src/save.c
 └─ freak/gfx.h      everything that draws
      ├─ video modes, frame, antialiasing                 src/video.c
      ├─ camera and loose triangles (EE + VU0)            src/world.c
      ├─ skinned meshes (VU1)                             src/skin.c, src/skin.vsm
      ├─ 2D                                               src/draw2d.c
      ├─ video memory                                     src/texture.c
      └─ governor                                         src/quality.c
```

`src/packet.h` writes the drawing list and `src/gfx_internal.h` is what the drawing modules share. Nothing outside `src`
should include them.

## A frame

1. `fk_frame_begin` opens a list: at 480 lines, the copy of the previous frame to the visible buffer goes first.
2. Every `fk_draw_*` appends to it. Nothing is drawn yet.
3. `fk_frame_end` waits for the *previous* list to finish, waits for the vertical sync, shows that frame and sends the new
   list off. While the GS draws it, the EE is already building the next one.

So a picture reaches the screen one or two frames after its input was read, and EE and GS work at the same time.

All of it is one DMA chain through VIF1: GS register writes go as DIRECT, and skinned meshes are referenced where they
are and unpacked into VU1. One path keeps the order of what the EE and VU1 draw. There are two lists of 3 MB, written
uncached; drawing that does not fit is dropped and reported, never written past the end.

## Coordinates

- World: metres, Y up. The ground of the shadows is `y = 0`.
- Clip space is scaled so that `|x| <= w` is the guard band (2000 pixels from the centre) instead of the screen. The GS
  scissors what is between the two for free, and only what leaves the guard band has to be clipped.
- Depth is `offset + scale / w`. `FkCamera.nearest` lets a scene give up what is right in front of the camera in exchange
  for precision far away, which matters in the 16 bits of 720p.
- 2D: 640x448 in every mode. In 720p a virtual pixel is not square; `fk_video_aspect` says how much.

## Skinned meshes

`tools/skinmesh.py` cuts a mesh into strips and packs them into batches of up to 52 vertices, each with its GIF tags. VU1
unpacks one batch while it runs the previous one. For each vertex the microprogram mixes two bones and writes three
things at once:

- the texture coordinates and position of the **colour** pass,
- the coordinate in the **light** ramp, which is drawn over the same triangles with a blend that multiplies and adds,
- a position pushed along the normal for the **outline**.

It works out which way each triangle turns on screen and uses the ADC bit to skip it: the colour keeps front faces, the
outline back faces. That is why the mesh stores the winding of every strip vertex.

`fk_draw_skinned_shadow` flattens the mesh onto the ground along the light. It uses destination alpha to darken each
pixel only once, so overlapping limbs and bodies do not add up.

## Video memory

| | 480i, 480p | 720p |
|---|---|---|
| Drawing buffers | 640x448, 32 bits | 2 of 640x720, 16 bits |
| Shown | a dithered 16-bit copy | the same buffers |
| Depth | 24 bits | 16 bits |
| Left for textures | about 1.2 MB | about 1.3 MB |

Textures are handed out in order and freed all at once. A texture that does not fit returns `FK_NO_TEXTURE` and leaves a
message; the game goes on. The antialiasing reads its copy of the frame from the depth buffer, which nobody needs by
then.

## The governor

After each frame the engine knows how long EE, VU1 and GS really took. Four expensive frames raise `fk_quality_level`,
from 0 to 3; three seconds of calm lower it. If going back fails soon, the wait doubles, so a scene that sits on the edge
does not swing. The engine turns antialiasing off above level 1. The rest is up to the game: fewer polygons, no shadows
for the public, whatever it can spare.

## Saves

`save.c` never overwrites its only good copy. It reads both, replaces the older one with a higher serial number, and reads
it back before saying "saved". `tests/test_save.c` cuts the power after every possible write and checks that one of the
two games is always there.

A card that is not formatted is reported, never formatted.

## What the emulator hides

Things that worked in PCSX2 and failed on the console, and how the engine deals with them:

- **Large texture coordinates.** The GS keeps few bits for them. Repeat a texture with small tiles that start near zero,
  not with one polygon of hundreds of repeats.
- **VIF1 does not wait for XGKICK.** Without a FLUSH before each upload, the next mesh overwrites the one still being sent.
- **PADMAN on a shared bus.** Loaders that read the game from a memory card adapter use the same bus as the pads. The
  engine only uses the `X` modules of the console's ROM.
- **IOP reset from a disc.** It would throw away the loader's own disc driver, so `fk_system_init` skips it there.
- **Forced video modes.** Some loaders turn 480i into 480p. Changing mode then loses the picture, so the engine counts the
  lines of a frame at start-up.
- **Speed.** Emulated EE, VU1 and GS times are only a hint.
