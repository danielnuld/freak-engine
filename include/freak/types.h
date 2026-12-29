/* types.h: the few types every module shares. Metres, radians, right-handed, Y up. */
#ifndef FREAK_TYPES_H
#define FREAK_TYPES_H

#include <tamtypes.h>

typedef struct {
    float x, y, z;
} FkVec3;

/* Column major, the layout VU0 and VU1 read. A bone matrix must be affine (last row 0 0 0 1). */
typedef struct {
    float m[16];
} __attribute__((aligned(16))) FkMat4;

/* Packed as the GS wants it: 0xAABBGGRR. 0x80 is 1.0, both for modulating a texture and for alpha. */
typedef u32 FkColor;
#define FK_RGBA(r, g, b, a) ((FkColor)((r) | (g) << 8 | (b) << 16 | (u32)(a) << 24))

#endif
