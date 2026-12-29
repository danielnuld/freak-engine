/* gfx.h: video modes, textures, 3D, skinned meshes and 2D.

   One frame is: fk_frame_begin, fk_camera_set, 3D, fk_antialias (optional), 2D, fk_frame_end.
   Nothing is drawn until fk_frame_end hands the list to the hardware; the EE goes on with the next frame meanwhile. */
#ifndef FREAK_GFX_H
#define FREAK_GFX_H

#include "freak/types.h"

/* ---- video ---- */

typedef enum { FK_VIDEO_480I, FK_VIDEO_480P, FK_VIDEO_720P, FK_VIDEO_MODES } FkVideoMode;

/* 2D always uses this virtual screen, whatever the mode. */
enum { FK_SCREEN_WIDTH = 640, FK_SCREEN_HEIGHT = 448 };

void fk_gfx_init(void);

/* Call between frames. Every texture is dropped: create them again afterwards. When the loader forces its own mode
   (see fk_video_is_forced) any request becomes 480i, because another one would lose the picture. */
void fk_video_set_mode(FkVideoMode mode);
FkVideoMode fk_video_mode(void);
int fk_video_is_forced(void);

/* 1 in 4:3 and 0.75 in 16:9: multiply a 2D width by it so that a drawing does not look stretched. */
float fk_video_aspect(void);

/* ---- frame ---- */

void fk_frame_begin(FkColor background);
void fk_frame_end(void);
int fk_frame_triangles(void);

/* Softens jagged edges. Call it after the 3D and before the 2D, which stays sharp. */
void fk_antialias(void);
void fk_antialias_enable(int enabled);

/* ---- quality governor: gives up detail before it gives up frames ---- */

/* 0 full detail. 1: use lighter meshes for small things. 2: antialiasing is off too. 3: light meshes everywhere.
   The engine moves the level; choosing the mesh for it is up to the game. */
int fk_quality_level(void);
int fk_quality_smoothness(void); /* percentage of frames that arrived on time since the last reset */
float fk_quality_worst(void);    /* the slowest one, in frames: 1 is exactly on time */
void fk_quality_reset(void);

/* ---- textures ---- */

enum { FK_MAX_TEXTURES = 160, FK_MAX_PALETTES = 32, FK_MAX_MIPS = 3, FK_NO_TEXTURE = -1 };

typedef struct {
    const void *pixels;     /* 16-byte aligned; reduced copies follow the full image, each half the size. NULL only
                               reserves the place, to fill it with fk_texture_set_pixels */
    const void *palette;    /* RGBA32 in CSM1 order (tools/texture.py). NULL for 32-bit textures, and for the ones that
                               will take theirs from fk_texture_use_palette */
    int width, height;      /* powers of two */
    int bits;               /* 4, 8 or 32 */
    int mip_levels;         /* how many reduced copies follow, up to FK_MAX_MIPS */
    float texels_per_metre; /* only for mipmapped ground: picks the level by distance */
} FkTexture;

/* Returns an id, or FK_NO_TEXTURE when video memory or the table is full. The pixels must stay in memory. */
int fk_texture_create(const FkTexture *texture);
void fk_texture_set_palette(int id, const void *palette);

/* Another image of the same size in the same place, in order with the drawing: several characters can take turns in one
   texture within a frame. Pass changes = 1 when the pixels may be modified before the frame ends. */
void fk_texture_set_pixels(int id, const void *pixels, int changes);

/* Palettes of their own, to see one 8-bit texture in several colourings. Returns an id, or FK_NO_TEXTURE when full.
   fk_texture_use_palette is only a note for the next drawing and costs nothing. */
int fk_palette_create(const void *colors);
void fk_palette_set(int palette, const void *colors);
void fk_texture_use_palette(int id, int palette);

void fk_texture_free_all(void);
u32 fk_texture_free_bytes(void);

/* ---- 3D ---- */

typedef struct {
    FkVec3 eye, target;
    float fov;     /* vertical, radians */
    float nearest; /* metres to the closest thing that can be on screen; 0 when unknown. A larger value spreads the
                      depth buffer better, which matters in 720p, where it has 16 bits */
} FkCamera;

void fk_camera_set(const FkCamera *camera);

/* Direction towards the light, normalised. Shadows are cast on the plane y = 0. */
void fk_light_set(FkVec3 direction);

/* Virtual screen position of a point. Returns 0 when it is behind the camera. */
int fk_project(FkVec3 point, float *x, float *y);

/* Whether any part of a sphere can be on screen: to skip what is not. */
int fk_sphere_is_visible(FkVec3 centre, float radius);

typedef struct {
    float x, y, z;
    FkColor color;
    float s, t;
} FkVertex;

typedef enum { FK_OPAQUE, FK_CUTOUT, FK_BLEND } FkSurface;

/* Loose triangles in world space, clipped against the screen. */
void fk_draw_triangles(const FkVertex *vertices, int triangle_count, int texture, FkSurface surface);

/* pairs: which points each line joins. A line with an end behind the camera or far off the screen is not drawn. */
enum { FK_MAX_LINE_POINTS = 1024 };
void fk_draw_lines(const FkVec3 *points, int point_count, const u16 (*pairs)[2], int pair_count, FkColor color);

/* 2D is drawn in front of everything. To put 3D over it (a figure on a menu), switch this off before the 2D and on
   again before the 3D. fk_frame_begin leaves it on. */
void fk_depth_write(int enabled);

/* A flat strip from a to b that always faces the camera: trails, rays, ropes. */
void fk_draw_ribbon(FkVec3 a, FkVec3 b, float width_a, float width_b, FkColor color_a, FkColor color_b);

/* ---- skinned meshes, on VU1 ---- */

enum { FK_MAX_BONES = 15 };

/* Made by tools/skinmesh.py. */
typedef struct {
    const void *stream;
    int quadwords, triangles;
} FkSkinMesh;

/* outline: metres the dark back faces grow, 0 for none. */
void fk_draw_skinned(const FkSkinMesh *mesh, int texture, const FkMat4 *bones, int bone_count, float outline);
void fk_draw_skinned_shadow(const FkSkinMesh *mesh, const FkMat4 *bones, int bone_count);

/* The same for a body in pieces (torso, head, hair), which sends the bones once. Between begin and end only fk_skin_*
   and fk_texture_* may be called. The texture is not used for shadows. */
void fk_skin_begin(const FkMat4 *bones, int bone_count, float outline);
void fk_skin_shadow_begin(const FkMat4 *bones, int bone_count);
void fk_skin_draw(const FkSkinMesh *mesh, int texture);
void fk_skin_end(void);

/* Brings the pieces that follow some metres closer in the depth buffer, without moving them: for layers that sit
   millimetres over the skin. body: roughly where it is. */
void fk_skin_pull(float metres, FkVec3 body);

/* ---- 2D, in virtual screen units ---- */

void fk_rect(float x, float y, float width, float height, FkColor color);
void fk_disc(float x, float y, float radius, FkColor color);

/* Convex polygon, x and y interleaved. Opaque ones get a soft one-pixel border. */
void fk_polygon(const float *points, int count, FkColor color);

/* A piece of a texture, from (u0, v0) to (u1, v1) in 0..1. A negative size mirrors it. */
void fk_image(int texture, float x, float y, float width, float height, float u0, float v0, float u1, float v1,
              FkColor color);

/* Plain 8x8 text for tools and debugging. size is the height of a line. */
void fk_text(const char *text, float x, float y, float size, FkColor color);

#endif
