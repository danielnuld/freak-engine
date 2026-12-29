/* draw2d.c: flat drawing over the frame, always in front. Coordinates are the virtual 640x448 screen. */
#include "gfx_internal.h"

#include <math.h>

extern u8 msx[]; /* the 8x8 font of ps2sdk's libdebug, one byte per row */

static float clamp(float value, float low, float high)
{
    return value < low ? low : value > high ? high : value;
}

/* A vertex in front of everything. The clamp keeps far coordinates inside the GS area. */
static u64 vertex(float x, float y)
{
    u64 front = (screen.copies_out ? 0xffffffull : 0xffffull) << 32;
    float gx  = clamp(x, -1600, 2200) + GS_CENTER - FK_SCREEN_WIDTH / 2;
    float gy  = (clamp(y, -1600, 2200) - FK_SCREEN_HEIGHT / 2) * screen.height / FK_SCREEN_HEIGHT + GS_CENTER;
    return gs_xy(gx, gy) | front;
}

void fk_rect(float x, float y, float width, float height, FkColor color)
{
    if (!packet_has_room(256)) return;
    packet_open();
    packet_registers(4);
    packet_register(GS_PRIM, PRIM_SPRITE | PRIM_ALPHA);
    packet_register(GS_RGBAQ, color);
    packet_register(GS_XYZ2, vertex(x, y));
    packet_register(GS_XYZ2, vertex(x + width, y + height));
    packet_close();
    triangle_count += 2;
}

void fk_disc(float x, float y, float radius, FkColor color)
{
    enum { SIDES = 12 };
    float points[SIDES * 2];
    for (int i = 0; i < SIDES; i++) {
        float angle       = i * (2 * (float)M_PI / SIDES);
        points[i * 2]     = x + cosf(angle) * radius * fk_video_aspect();
        points[i * 2 + 1] = y + sinf(angle) * radius;
    }
    fk_polygon(points, SIDES, color);
}

/* Twice the signed area tells which way the points turn. */
static float turning(const float *points, int count)
{
    float area = 0;
    for (int i = 0; i < count; i++) {
        const float *a = points + i * 2, *b = points + (i + 1) % count * 2;
        area += a[0] * b[1] - b[0] * a[1];
    }
    return area < 0 ? -1 : 1;
}

/* One real pixel around the shape that fades outwards. */
static void soft_border(const float *points, int count, FkColor color)
{
    float outward = turning(points, count);
    float pixel   = (float)FK_SCREEN_HEIGHT / screen.height;
    u32 clear     = color & 0xffffff;
    int drawn     = 0;
    packet_open();
    packet_registers(1);
    packet_register(GS_PRIM, PRIM_TRIANGLE | PRIM_GOURAUD | PRIM_ALPHA);
    packet_list_open(0x515151ull, 6);
    for (int i = 0; i < count; i++) {
        const float *a = points + i * 2, *b = points + (i + 1) % count * 2;
        float normal_x = (b[1] - a[1]) / pixel, normal_y = a[0] - b[0];
        float length = sqrtf(normal_x * normal_x + normal_y * normal_y);
        if (length < .5f) continue;
        normal_x    = normal_x / length * outward;
        normal_y    = normal_y / length * outward * pixel;
        u64 inner_a = vertex(a[0], a[1]), inner_b = vertex(b[0], b[1]);
        u64 outer_a      = vertex(a[0] + normal_x, a[1] + normal_y);
        u64 outer_b      = vertex(b[0] + normal_x, b[1] + normal_y);
        const u64 quad[] = {color, inner_a, color, inner_b, clear, outer_a,
                            color, inner_b, clear, outer_a, clear, outer_b};
        for (unsigned k = 0; k < sizeof quad / sizeof *quad; k++)
            *packet.cursor++ = quad[k];
        drawn += 2;
    }
    packet_list_close(drawn);
    packet_close();
}

void fk_polygon(const float *points, int count, FkColor color)
{
    enum { NEARLY_OPAQUE = 0x70 };
    if (count < 3 || !packet_has_room(count * 128 + 256)) return;
    packet_open();
    packet_registers(2);
    packet_register(GS_PRIM, PRIM_TRIANGLE | PRIM_ALPHA);
    packet_register(GS_RGBAQ, color);
    packet_list_open(REG_XYZ2 | REG_XYZ2 << 4 | REG_XYZ2 << 8, 3);
    for (int i = 1; i < count - 1; i++) {
        *packet.cursor++ = vertex(points[0], points[1]);
        *packet.cursor++ = vertex(points[i * 2], points[i * 2 + 1]);
        *packet.cursor++ = vertex(points[i * 2 + 2], points[i * 2 + 3]);
    }
    packet_list_close(count - 2);
    packet_close();
    triangle_count += count - 2;
    /* On translucent shapes the joints of the border would show. */
    if (color >> 24 >= NEARLY_OPAQUE) soft_border(points, count, color);
}

/* ---- images ---- */

static void swap(float *a, float *b)
{
    float keep = *a;
    *a         = *b;
    *b         = keep;
}

/* A texture coordinate in 1/16 of a texel, half a pixel in so that the image lands centred. */
static u64 texel(float fraction, float size, float half_pixel)
{
    return (u64)clamp(fraction * size + half_pixel, 0, size);
}

void fk_image(int texture, float x, float y, float width, float height, float u0, float v0, float u1, float v1,
              FkColor color)
{
    if (texture == FK_NO_TEXTURE || width == 0 || height == 0 || !packet_has_room(1024)) return;
    if (width < 0) {
        x += width;
        width = -width;
        swap(&u0, &u1);
    }
    if (height < 0) {
        y += height;
        height = -height;
        swap(&v0, &v1);
    }
    /* The visible part, as fractions of the image. */
    float left = fmaxf(0, -x / width), right = fminf(1, (FK_SCREEN_WIDTH - x) / width);
    float top = fmaxf(0, -y / height), bottom = fminf(1, (FK_SCREEN_HEIGHT - y) / height);
    if (left >= right || top >= bottom) return;

    float texture_w = texture_width(texture) * 16, texture_h = texture_height(texture) * 16;
    float span_u = u1 - u0, span_v = v1 - v0;
    float half_u = span_u * texture_w / width * .5f;
    float half_v = span_v * texture_h / (height * screen.height / FK_SCREEN_HEIGHT) * .5f;
    texture_bind(texture, 0);
    packet_open();
    packet_registers(6);
    packet_register(GS_PRIM, PRIM_SPRITE | PRIM_TEXTURE | PRIM_ALPHA | PRIM_UV);
    packet_register(GS_RGBAQ, color);
    packet_register(GS_UV, texel(u0 + span_u * left, texture_w, half_u) | texel(v0 + span_v * top, texture_h, half_v)
                                                                              << 16);
    packet_register(GS_XYZ2, vertex(x + left * width, y + top * height));
    packet_register(GS_UV, texel(u0 + span_u * right, texture_w, half_u) |
                               texel(v0 + span_v * bottom, texture_h, half_v) << 16);
    packet_register(GS_XYZ2, vertex(x + right * width, y + bottom * height));
    packet_close();
    triangle_count += 2;
}

/* ---- text ---- */

/* ponytail: one rectangle per run of lit pixels, no texture. Fine for a few lines; a game wants its own atlas and
   fk_image. */
static void glyph(char letter, float x, float y, float pixel, FkColor color)
{
    const u8 *rows = msx + (u8)letter * 8;
    float pixel_x  = pixel * fk_video_aspect();
    for (int row = 0; row < 8; row++) {
        for (int column = 0; column < 8; column++) {
            int run = 0;
            while (column + run < 8 && rows[row] & 0x80 >> (column + run))
                run++;
            if (run) fk_rect(x + column * pixel_x, y + row * pixel, run * pixel_x, pixel, color);
            column += run;
        }
    }
}

void fk_text(const char *text, float x, float y, float size, FkColor color)
{
    float pixel = size / 8;
    for (float pen = x; *text; text++) {
        glyph(*text, pen, y, pixel, color);
        pen += size * fk_video_aspect();
    }
}
