/* embed.h: files made by the tools, linked into the ELF. */
#ifndef FREAK_EMBED_H
#define FREAK_EMBED_H

#include "freak/gfx.h"
#include <stddef.h>

/* At file scope: FK_EMBED(ground, "ground.tex"); gives const u8 ground[] and ground_end[]. The 64-byte alignment is for
   the DMA. */
#define FK_EMBED(name, path)                                                                                           \
    __asm__(".section .rodata\n.balign 64\n.global " #name ", " #name "_end\n" #name ": .incbin \"" path "\"\n" #name  \
            "_end:\n.balign 64\n.previous\n");                                                                         \
    extern const u8 name[], name##_end[]

/* Header of the files written by tools/skinmesh.py. */
typedef struct {
    u32 magic;
    int quadwords, triangles;
    u32 reserved;
} FkSkinMeshFile;

/* Header of the files written by tools/texture.py. Offsets count from the start of the file; 0 is no palette. */
typedef struct {
    u32 magic;
    int width, height, bits, mip_levels;
    u32 palette, pixels;
    float texels_per_metre;
} FkTextureFile;

static inline FkSkinMesh fk_skin_mesh_from(const void *file)
{
    const FkSkinMeshFile *header = file;
    return (FkSkinMesh){header + 1, header->quadwords, header->triangles};
}

static inline FkTexture fk_texture_from(const void *file)
{
    const FkTextureFile *header = file;
    const u8 *bytes             = file;
    return (FkTexture){.pixels           = bytes + header->pixels,
                       .palette          = header->palette ? bytes + header->palette : NULL,
                       .width            = header->width,
                       .height           = header->height,
                       .bits             = header->bits,
                       .mip_levels       = header->mip_levels,
                       .texels_per_metre = header->texels_per_metre};
}

#endif
