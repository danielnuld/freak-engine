/* gfx_internal.h: what the drawing modules share with each other and nobody else. */
#ifndef FREAK_GFX_INTERNAL_H
#define FREAK_GFX_INTERNAL_H

#include "freak/gfx.h"
#include "packet.h"

/* The GS drawing area is 4096 wide; the screen sits at its centre. */
#define GS_CENTER 2048
/* Pixels from the centre that the GS can still scissor by itself. Beyond it the EE clips. */
#define GUARD_BAND 2000.f
#define NEAR_PLANE .25f

typedef struct {
    int mode;
    int width, height;
    int color_format, depth_format;
    int copies_out; /* 480 lines: draws in 32 bits and shows a dithered 16-bit copy */
    u32 frame[2], depth, target;
    float depth_max;
} Screen;

typedef struct {
    FkMat4 view_projection;
    FkMat4 shadow; /* flattens onto y = 0 first */
    FkVec3 eye;
    float slope_x, slope_y;          /* half the width and height seen at one metre */
    float depth_offset, depth_scale; /* depth = offset + scale / w */
    float focal;                     /* pixels */
} View;

typedef enum { BLEND_ALPHA, BLEND_SHADE } BlendMode;

extern Screen screen;
extern View view;
extern FkVec3 light;
extern int triangle_count;

/* video.c */
u64 gs_test(int depth, int alpha, int once);
u64 gs_depth(int writes);
u64 gs_blend(BlendMode mode);
void set_default_state(int writes_depth);
u32 clock_cycles(void);

static inline u64 gs_xy(float x, float y)
{
    return (u64)(u32)(x * 16) | (u64)(u32)(y * 16) << 16;
}

/* texture.c */
void texture_memory_reset(u32 first_free);
void texture_memory_pin(void);
u32 texture_reserve(u32 bytes);
u32 texture_footprint(int width, int height, int bits);
void texture_upload(u32 address, const void *pixels, int width, int height, int bits, int copy);
u64 texture_tex0(u32 address, u32 palette, int width, int height, int bits, int replaces);
void texture_bind(int id, int repeats);
u64 texture_tex0_of(int id);
int texture_width(int id);
int texture_height(int id);

/* world.c */
float view_depth(FkVec3 point);
void world_emit(const FkVertex *vertices, int count, int textured, int blended);

/* skin.c */
void skin_upload_program(void);

#endif
