/* world.c: the camera, and loose triangles projected on the EE with VU0 in macro mode. What crosses the near plane or
   leaves the GS guard band is clipped in C, which is rare enough not to matter. */
#include "gfx_internal.h"

#include <math.h>
#include <string.h>

enum { BATCH = 1500, VERTEX_BYTES = 24, MAX_CLIPPED = 12 };

#define FAR_PLANE 500.f
/* Shadows float this many metres over the ground, so that they do not flicker with it. */
#define SHADOW_LIFT .013f

View view;
FkVec3 light = {.4556f, .7404f, .4936f};

/* ---- vectors ---- */

static FkVec3 subtract(FkVec3 a, FkVec3 b)
{
    return (FkVec3){a.x - b.x, a.y - b.y, a.z - b.z};
}

static float dot(FkVec3 a, FkVec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static FkVec3 cross(FkVec3 a, FkVec3 b)
{
    return (FkVec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static FkVec3 normalize(FkVec3 a)
{
    float length = sqrtf(dot(a, a));
    float scale  = length > 1e-6f ? 1 / length : 0;
    return (FkVec3){a.x * scale, a.y * scale, a.z * scale};
}

/* ---- camera ---- */

void fk_light_set(FkVec3 direction)
{
    light = direction;
}

/* The same view after sliding every point along the light down to y = 0. */
static void set_shadow_matrix(void)
{
    const float *m = view.view_projection.m;
    float *shadow  = view.shadow.m;
    float slide_x = light.x / light.y, slide_z = light.z / light.y;
    for (int row = 0; row < 4; row++) {
        shadow[row]      = m[row];
        shadow[4 + row]  = -slide_x * m[row] - slide_z * m[8 + row];
        shadow[8 + row]  = m[8 + row];
        shadow[12 + row] = m[12 + row] + SHADOW_LIFT * m[4 + row];
    }
}

/* Clip space is scaled so that |x| <= w means inside the guard band, and z < -w closer than the near plane. */
void fk_camera_set(const FkCamera *camera)
{
    FkVec3 back  = normalize(subtract(camera->eye, camera->target));
    FkVec3 right = normalize(cross((FkVec3){0, 1, 0}, back));
    FkVec3 up    = cross(back, right);
    float shape  = fk_video_aspect() < 1 ? 16.f / 9 : 4.f / 3;
    float zoom   = 1 / tanf(camera->fov / 2);
    float zoom_y = zoom * screen.height / 2 / GUARD_BAND;
    float zoom_x = zoom_y * ((float)screen.width / screen.height) / shape;

    const float rows[3][4] = {{right.x, right.y, right.z, -dot(right, camera->eye)},
                              {up.x, up.y, up.z, -dot(up, camera->eye)},
                              {back.x, back.y, back.z, -dot(back, camera->eye)}};
    float *m               = view.view_projection.m;
    for (int column = 0; column < 4; column++) {
        float w           = -rows[2][column];
        m[column * 4]     = zoom_x * rows[0][column];
        m[column * 4 + 1] = -zoom_y * rows[1][column];
        m[column * 4 + 2] = w - (column == 3 ? 2 * NEAR_PLANE : 0);
        m[column * 4 + 3] = w;
    }
    view.eye     = camera->eye;
    view.focal   = zoom * screen.height / 2;
    view.slope_x = shape / zoom;
    view.slope_y = 1 / zoom;
    set_shadow_matrix();

    float closest = screen.copies_out ? NEAR_PLANE : .5f;
    if (camera->nearest > closest) closest = camera->nearest;
    view.depth_scale  = screen.depth_max / (1 / closest - 1 / FAR_PLANE);
    view.depth_offset = -view.depth_scale / FAR_PLANE;
}

/* Metres in front of the camera. */
float view_depth(FkVec3 p)
{
    const float *m = view.view_projection.m;
    return m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
}

/* side: distance from the axis of the view. slope: half of what is seen at one metre. */
static int is_inside(float side, float depth, float slope, float radius)
{
    return fabsf(side) <= depth * slope + radius * sqrtf(1 + slope * slope);
}

int fk_sphere_is_visible(FkVec3 centre, float radius)
{
    float depth = view_depth(centre);
    if (depth < -radius) return 0;
    const float *m = view.view_projection.m;
    float to_x     = GUARD_BAND / (screen.width / 2) * view.slope_x;
    float to_y     = GUARD_BAND / (screen.height / 2) * view.slope_y;
    float x        = (m[0] * centre.x + m[4] * centre.y + m[8] * centre.z + m[12]) * to_x;
    float y        = (m[1] * centre.x + m[5] * centre.y + m[9] * centre.z + m[13]) * to_y;
    return is_inside(x, depth, view.slope_x, radius) && is_inside(y, depth, view.slope_y, radius);
}

int fk_project(FkVec3 p, float *x, float *y)
{
    const float *m = view.view_projection.m;
    float w        = view_depth(p);
    if (w < NEAR_PLANE) return 0;
    float scale  = GUARD_BAND / w;
    float squash = (float)FK_SCREEN_HEIGHT / screen.height;
    *x           = FK_SCREEN_WIDTH / 2 + (m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]) * scale;
    *y           = FK_SCREEN_HEIGHT / 2 + (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]) * scale * squash;
    return 1;
}

/* ---- projection on VU0 ---- */

/* In: clip[i] holds a world position. Out: clip[i] in clip space, pixel[i] = x and y in 12.4, depth, 1/w. */
typedef struct {
    float clip[3][4];
    int pixel[3][4];
} __attribute__((aligned(16))) Triangle;

static void load_projection(void)
{
    static float constants[2][4] __attribute__((aligned(16)));
    constants[0][0] = constants[0][1] = GUARD_BAND;
    constants[0][2]                   = view.depth_scale / 16;
    constants[0][3]                   = 0;
    constants[1][0] = constants[1][1] = GS_CENTER;
    constants[1][2]                   = view.depth_offset / 16;
    constants[1][3]                   = screen.depth_max / 16;
    asm volatile("lqc2 $vf20,0(%0)\n lqc2 $vf21,16(%0)\n lqc2 $vf22,32(%0)\n lqc2 $vf23,48(%0)\n"
                 "lqc2 $vf24,0(%1)\n lqc2 $vf25,16(%1)\n"
                 :
                 : "r"(view.view_projection.m), "r"(constants)
                 : "memory");
}

/* clang-format off */
#define TRANSFORM(out, in) \
    "vmulax $ACC,$vf20," in "x\n vmadday $ACC,$vf21," in "y\n vmaddaz $ACC,$vf22," in "z\n vmaddw " out ",$vf23,$vf0w\n"
#define TO_PIXELS(out, in, next_division) \
    "vaddw.z " in ",$vf0,$vf0w\n vwaitq\n vmulq.xyz " in "," in ",$Q\n vmulq.w " out ",$vf0,$Q\n" next_division \
    "vmulaw.xyz $ACC,$vf25,$vf0w\n vmadd.xyz " out "," in ",$vf24\n vminiw.z " out "," out ",$vf25w\n" \
    "vftoi4.xyz " out "," out "\n"
/* clang-format on */

/* Returns the 18 clip flags: 6 per vertex, the last vertex in the low bits. */
static inline u32 project_triangle(Triangle *t)
{
    u32 flags;
    asm volatile(
        "lqc2 $vf1,0(%1)\n lqc2 $vf2,16(%1)\n lqc2 $vf3,32(%1)\n"                   /* */
        TRANSFORM("$vf4", "$vf1") TRANSFORM("$vf5", "$vf2") "vdiv $Q,$vf0w,$vf4w\n" /* */
        TRANSFORM("$vf6",
                  "$vf3") "vclipw.xyz $vf4,$vf4w\n vclipw.xyz $vf5,$vf5w\n"                                 /* */
                          "sqc2 $vf4,0(%1)\n vclipw.xyz $vf6,$vf6w\n sqc2 $vf5,16(%1)\n sqc2 $vf6,32(%1)\n" /* */
        TO_PIXELS("$vf7", "$vf4", "vdiv $Q,$vf0w,$vf5w\n")                                                  /* */
        TO_PIXELS("$vf8", "$vf5", "vdiv $Q,$vf0w,$vf6w\n")                                                  /* */
        TO_PIXELS("$vf9", "$vf6", "")                                                                       /* */
        "sqc2 $vf7,48(%1)\n sqc2 $vf8,64(%1)\n sqc2 $vf9,80(%1)\n cfc2 %0,$vi18\n"
        : "=r"(flags)
        : "r"(t)
        : "memory");
    return flags & 0x3ffff;
}

/* ---- clipping ---- */

typedef struct {
    float x, y, w, s, t;
    u32 color;
} ClipVertex;

typedef enum { CLIP_NEAR, CLIP_LEFT, CLIP_RIGHT, CLIP_TOP, CLIP_BOTTOM, CLIP_PLANES } ClipPlane;

static float plane_distance(const ClipVertex *v, ClipPlane plane)
{
    switch (plane) {
    case CLIP_NEAR:
        return v->w - NEAR_PLANE;
    case CLIP_LEFT:
        return v->w + v->x;
    case CLIP_RIGHT:
        return v->w - v->x;
    case CLIP_TOP:
        return v->w + v->y;
    default:
        return v->w - v->y;
    }
}

static u32 mix_colors(u32 a, u32 b, float t)
{
    u32 mixed = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        int from = a >> shift & 255, to = b >> shift & 255;
        mixed |= (u32)(int)(from + (to - from) * t) << shift;
    }
    return mixed;
}

static ClipVertex mix_vertices(const ClipVertex *a, const ClipVertex *b, float t)
{
    return (ClipVertex){.x     = a->x + (b->x - a->x) * t,
                        .y     = a->y + (b->y - a->y) * t,
                        .w     = a->w + (b->w - a->w) * t,
                        .s     = a->s + (b->s - a->s) * t,
                        .t     = a->t + (b->t - a->t) * t,
                        .color = mix_colors(a->color, b->color, t)};
}

static int clip_polygon(const ClipVertex *in, int count, ClipVertex *out, ClipPlane plane)
{
    int kept = 0;
    for (int i = 0; i < count; i++) {
        const ClipVertex *a = &in[i], *b = &in[(i + 1) % count];
        float from = plane_distance(a, plane), to = plane_distance(b, plane);
        if (from >= 0) out[kept++] = *a;
        if ((from < 0) != (to < 0)) out[kept++] = mix_vertices(a, b, from / (from - to));
    }
    return kept;
}

static void emit_clipped_vertex(const ClipVertex *v, int textured)
{
    float q     = 1 / v->w;
    float depth = view.depth_offset + view.depth_scale * q;
    if (depth > screen.depth_max) depth = screen.depth_max;
    float *f = (float *)packet.cursor;
    if (textured) {
        *f++ = v->s * q;
        *f++ = v->t * q;
    }
    *(u32 *)f     = v->color;
    f[1]          = q;
    u64 *position = (u64 *)(f + 2);
    *position     = gs_xy(v->x * q * GUARD_BAND + GS_CENTER, v->y * q * GUARD_BAND + GS_CENTER) | (u64)(u32)depth << 32;
    packet.cursor = position + 1;
}

/* Returns the triangles that came out. */
static int emit_clipped(const Triangle *triangle, const FkVertex *source, int textured)
{
    ClipVertex buffers[2][MAX_CLIPPED];
    ClipVertex *polygon = buffers[0], *next = buffers[1];
    int count = 3;
    for (int i = 0; i < 3; i++) {
        const float *p = triangle->clip[i];
        polygon[i]     = (ClipVertex){p[0], p[1], p[3], source[i].s, source[i].t, source[i].color};
    }
    for (ClipPlane plane = 0; plane < CLIP_PLANES; plane++) {
        count = clip_polygon(polygon, count, next, plane);
        if (count < 3) return 0;
        ClipVertex *swap = polygon;
        polygon          = next;
        next             = swap;
    }
    for (int i = 1; i < count - 1; i++) {
        emit_clipped_vertex(&polygon[0], textured);
        emit_clipped_vertex(&polygon[i], textured);
        emit_clipped_vertex(&polygon[i + 1], textured);
    }
    return count - 2;
}

/* ---- triangles ---- */

static int is_off_screen(const Triangle *triangle)
{
    const int left = (GS_CENTER - screen.width / 2) * 16, right = (GS_CENTER + screen.width / 2) * 16;
    const int top = (GS_CENTER - screen.height / 2) * 16, bottom = (GS_CENTER + screen.height / 2) * 16;
    const int *a = triangle->pixel[0], *b = triangle->pixel[1], *c = triangle->pixel[2];
    return (a[0] < left && b[0] < left && c[0] < left) || (a[0] > right && b[0] > right && c[0] > right) ||
           (a[1] < top && b[1] < top && c[1] < top) || (a[1] > bottom && b[1] > bottom && c[1] > bottom);
}

static void emit_projected(const Triangle *triangle, const FkVertex *source, int textured)
{
    u64 *out = packet.cursor;
    for (int i = 0; i < 3; i++) {
        const int *pixel = triangle->pixel[i];
        float q          = ((const float *)pixel)[3];
        if (textured) {
            ((float *)out)[0] = source[i].s * q;
            ((float *)out)[1] = source[i].t * q;
            out++;
        }
        ((u32 *)out)[0]   = source[i].color;
        ((float *)out)[1] = q;
        out[1]            = (u64)(u32)(pixel[0] | pixel[1] << 16) | (u64)(u32)pixel[2] << 32;
        out += 2;
    }
    packet.cursor = out;
}

static void open_triangle_list(int textured, int blended)
{
    const u64 plain = REG_RGBAQ | REG_XYZ2 << 4, mapped = REG_ST | REG_RGBAQ << 4 | REG_XYZ2 << 8;
    packet_registers(1);
    packet_register(GS_PRIM, PRIM_TRIANGLE | PRIM_GOURAUD | (textured ? PRIM_TEXTURE : 0) | (blended ? PRIM_ALPHA : 0));
    if (textured)
        packet_list_open(mapped | mapped << 12 | mapped << 24, 9);
    else
        packet_list_open(plain | plain << 8 | plain << 16, 6);
}

/* One block with its texture and state already set. The caller made sure that it fits. */
void world_emit(const FkVertex *vertices, int count, int textured, int blended)
{
    static Triangle triangle;
    int drawn = 0;
    load_projection();
    packet_open();
    open_triangle_list(textured, blended);
    for (const FkVertex *v = vertices; v < vertices + count * 3; v += 3) {
        for (int i = 0; i < 3; i++) {
            triangle.clip[i][0] = v[i].x;
            triangle.clip[i][1] = v[i].y;
            triangle.clip[i][2] = v[i].z;
        }
        u32 flags = project_triangle(&triangle);
        if (flags & flags >> 6 & flags >> 12 & 63) continue; /* the three vertices are out by the same side */
        if (flags) {
            drawn += emit_clipped(&triangle, v, textured);
            continue;
        }
        if (is_off_screen(&triangle)) continue;
        emit_projected(&triangle, v, textured);
        drawn++;
    }
    packet_list_close(drawn);
    packet_close();
    triangle_count += drawn;
}

static void set_surface(FkSurface surface)
{
    packet_open();
    packet_registers(4);
    packet_register(GS_FBA_1, surface == FK_BLEND); /* blending leaves a high alpha, so shadows fall there too */
    packet_register(GS_TEST_1, gs_test(1, surface == FK_CUTOUT, 0));
    packet_register(GS_ALPHA_1, gs_blend(BLEND_ALPHA));
    packet_register(GS_ZBUF_1, gs_depth(surface != FK_BLEND));
    packet_close();
}

void fk_draw_triangles(const FkVertex *vertices, int count, int texture, FkSurface surface)
{
    /* ponytail: room for every triangle clipped into three; a split by real size would waste less of the list */
    enum { WORST_CASE = 3 * 3 * VERTEX_BYTES };
    int textured = texture != FK_NO_TEXTURE;
    if (textured) texture_bind(texture, 1);
    if (surface != FK_OPAQUE) set_surface(surface);
    for (; count > 0; count -= BATCH, vertices += BATCH * 3) {
        int batch = count < BATCH ? count : BATCH;
        if (!packet_has_room(batch * WORST_CASE + 256)) break;
        world_emit(vertices, batch, textured, surface == FK_BLEND);
    }
    if (surface != FK_OPAQUE) set_surface(FK_OPAQUE);
}

void fk_draw_ribbon(FkVec3 a, FkVec3 b, float width_a, float width_b, FkColor color_a, FkColor color_b)
{
    FkVec3 middle           = {(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2};
    FkVec3 side             = normalize(cross(subtract(b, a), subtract(view.eye, middle)));
    FkVertex a0             = {a.x - side.x * width_a, a.y - side.y * width_a, a.z - side.z * width_a, color_a, 0, 0};
    FkVertex a1             = {a.x + side.x * width_a, a.y + side.y * width_a, a.z + side.z * width_a, color_a, 1, 0};
    FkVertex b0             = {b.x - side.x * width_b, b.y - side.y * width_b, b.z - side.z * width_b, color_b, 0, 1};
    FkVertex b1             = {b.x + side.x * width_b, b.y + side.y * width_b, b.z + side.z * width_b, color_b, 1, 1};
    const FkVertex strip[6] = {a0, a1, b1, a0, b1, b0};
    fk_draw_triangles(strip, 2, FK_NO_TEXTURE, FK_BLEND);
}

/* ---- lines ---- */

typedef struct {
    u64 position;
    int visible;
} LinePoint;

/* The projection takes three points at a time; the last group repeats its final point. */
static void project_line_points(const FkVec3 *points, int count, LinePoint *out)
{
    static Triangle group;
    load_projection();
    for (int first = 0; first < count; first += 3) {
        for (int i = 0; i < 3; i++) {
            const FkVec3 *p  = &points[first + i < count ? first + i : count - 1];
            group.clip[i][0] = p->x;
            group.clip[i][1] = p->y;
            group.clip[i][2] = p->z;
        }
        u32 flags = project_triangle(&group);
        for (int i = 0; i < 3 && first + i < count; i++) {
            const int *pixel        = group.pixel[i];
            out[first + i].visible  = !(flags >> (12 - 6 * i) & 63);
            out[first + i].position = (u64)(u32)(pixel[0] | pixel[1] << 16) | (u64)(u32)pixel[2] << 32;
        }
    }
}

void fk_draw_lines(const FkVec3 *points, int point_count, const u16 (*pairs)[2], int pair_count, FkColor color)
{
    static LinePoint projected[FK_MAX_LINE_POINTS];
    if (point_count < 1 || point_count > FK_MAX_LINE_POINTS || !packet_has_room(pair_count * 16 + 256)) return;
    project_line_points(points, point_count, projected);
    packet_open();
    packet_registers(2);
    packet_register(GS_PRIM, PRIM_LINE | PRIM_ALPHA);
    packet_register(GS_RGBAQ, color);
    packet_list_open(REG_XYZ2 | REG_XYZ2 << 4, 2);
    int drawn = 0;
    for (int i = 0; i < pair_count; i++) {
        const LinePoint *a = &projected[pairs[i][0]], *b = &projected[pairs[i][1]];
        if (!a->visible || !b->visible) continue;
        *packet.cursor++ = a->position;
        *packet.cursor++ = b->position;
        drawn++;
    }
    packet_list_close(drawn);
    packet_close();
}
