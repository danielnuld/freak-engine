/* texture.c: video memory for textures. It only grows; fk_texture_free_all empties it at once, which is how a game
   changes scene or video mode. Uploads travel inside the frame's list, in order with the drawing. */
#include "gfx_internal.h"

#include <kernel.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { VRAM_SIZE = 4 * 1024 * 1024, BLOCK = 256, INLINE_IMAGE = 2 };

typedef struct {
    FkTexture source;
    u32 address, palette;
    u32 mip_address[FK_MAX_MIPS];
} Slot;

static Slot slots[FK_MAX_TEXTURES];
static int slot_count;
static u32 palettes[FK_MAX_PALETTES];
static int palette_count;
static u32 vram_first, vram_next;

static int log2_of(int value)
{
    int power = 0;
    while (1 << power < value)
        power++;
    return power;
}

static int pixel_format(int bits)
{
    if (bits == 32) return GS_PSM_CT32;
    return bits == 8 ? GS_PSM_T8 : GS_PSM_T4;
}

/* Buffer width in units of 64 pixels. Indexed formats need an even number. */
static int buffer_width(int width, int bits)
{
    if (bits == 32) return (width + 63) / 64;
    return width <= 128 ? 2 : width / 64;
}

/* Bytes really touched: small textures do not fill their page from the start, so width * height is not enough. */
u32 texture_footprint(int width, int height, int bits)
{
    static const u8 wide[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21},
                                  {2, 3, 6, 7, 18, 19, 22, 23},
                                  {8, 9, 12, 13, 24, 25, 28, 29},
                                  {10, 11, 14, 15, 26, 27, 30, 31}};
    static const u8 tall[8][4] = {{0, 2, 8, 10},    {1, 3, 9, 11},    {4, 6, 12, 14},   {5, 7, 13, 15},
                                  {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};
    int block_w                = bits == 32 ? 8 : bits == 8 ? 16 : 32;
    int block_h                = bits == 32 ? 8 : 16;
    int columns                = bits == 4 ? 4 : 8;
    int rows                   = bits == 4 ? 8 : 4;
    int page_span              = buffer_width(width, bits) * 64 / (block_w * columns);
    int last                   = 0;
    for (int row = 0; row * block_h < height; row++) {
        for (int column = 0; column * block_w < width; column++) {
            int page  = row / rows * page_span + column / columns;
            int block = bits == 4 ? tall[row % rows][column % columns] : wide[row % rows][column % columns];
            if (page * 32 + block > last) last = page * 32 + block;
        }
    }
    return (last + 1) * BLOCK;
}

void texture_memory_reset(u32 first_free)
{
    vram_first = first_free;
    fk_texture_free_all();
}

/* What is reserved so far belongs to the engine and survives fk_texture_free_all. */
void texture_memory_pin(void)
{
    vram_first = vram_next;
}

void fk_texture_free_all(void)
{
    vram_next  = vram_first;
    slot_count = palette_count = 0;
}

u32 fk_texture_free_bytes(void)
{
    return VRAM_SIZE - vram_next;
}

/* 0 when it does not fit. Address 0 is always a frame buffer, so it is never a valid answer. */
u32 texture_reserve(u32 bytes)
{
    bytes = (bytes + BLOCK - 1) & ~(BLOCK - 1);
    if (vram_next + bytes > VRAM_SIZE) {
        printf("freak: video memory full, %u KB short\n", (unsigned)(vram_next + bytes - VRAM_SIZE) / 1024 + 1);
        return 0;
    }
    u32 address = vram_next;
    vram_next += bytes;
    return address;
}

/* copy: the source may change right after this call. */
void texture_upload(u32 address, const void *pixels, int width, int height, int bits, int copy)
{
    u32 quadwords = width * height * bits / 128;
    if ((u32)pixels & 15) copy = 1;
    if (!packet_has_room(256 + (copy ? quadwords * 16 : 0))) return;

    packet_open();
    packet_registers(4);
    packet_register(GS_BITBLTBUF, (u64)(address / BLOCK) << 32 | (u64)buffer_width(width, bits) << 48 |
                                      (u64)pixel_format(bits) << 56);
    packet_register(GS_TRXPOS, 0);
    packet_register(GS_TRXREG, width | (u64)height << 32);
    packet_register(GS_TRXDIR, 0);
    packet.cursor[0] = quadwords | 1u << 15 | (u64)INLINE_IMAGE << 58;
    packet.cursor[1] = 0;
    packet.cursor += 2;
    if (copy) {
        memcpy(packet.cursor, pixels, quadwords * 16);
        packet.cursor += quadwords * 2;
        packet_close();
    } else {
        packet_close();
        SyncDCache((void *)pixels, (u8 *)pixels + quadwords * 16);
        packet_reference(pixels, quadwords, VIF_DIRECT(quadwords));
    }

    packet_open();
    packet_registers(1);
    packet_register(GS_TEXFLUSH, 0);
    packet_close();
}

static void upload_palette(const Slot *slot, const void *palette, int copy)
{
    int small = slot->source.bits == 4;
    texture_upload(slot->palette, palette, small ? 8 : 16, small ? 2 : 16, 32, copy);
}

static void upload_mips(Slot *slot)
{
    const FkTexture *source = &slot->source;
    const u8 *pixels        = (const u8 *)source->pixels + source->width * source->height * source->bits / 8;
    int width = source->width, height = source->height;
    for (int level = 0; level < source->mip_levels; level++) {
        width /= 2;
        height /= 2;
        slot->mip_address[level] = texture_reserve(texture_footprint(width, height, source->bits));
        if (!slot->mip_address[level]) {
            slot->source.mip_levels = level;
            return;
        }
        texture_upload(slot->mip_address[level], pixels, width, height, source->bits, 0);
        pixels += width * height * source->bits / 8;
    }
}

int fk_texture_create(const FkTexture *texture)
{
    if (slot_count == FK_MAX_TEXTURES) return FK_NO_TEXTURE;
    Slot *slot = &slots[slot_count];
    *slot      = (Slot){.source = *texture};
    if (slot->source.mip_levels > FK_MAX_MIPS) slot->source.mip_levels = FK_MAX_MIPS;

    slot->address = texture_reserve(texture_footprint(texture->width, texture->height, texture->bits));
    if (!slot->address) return FK_NO_TEXTURE;
    if (texture->palette) {
        slot->palette = texture_reserve(texture->bits == 4 ? 256 : 1024);
        if (!slot->palette) return FK_NO_TEXTURE;
        upload_palette(slot, texture->palette, 0);
    }
    if (texture->pixels) {
        texture_upload(slot->address, texture->pixels, texture->width, texture->height, texture->bits, 0);
        upload_mips(slot);
    }
    return slot_count++;
}

void fk_texture_set_palette(int id, const void *palette)
{
    if (id >= 0 && id < slot_count) upload_palette(&slots[id], palette, 1);
}

void fk_texture_set_pixels(int id, const void *pixels, int changes)
{
    if (id < 0 || id >= slot_count) return;
    const FkTexture *source = &slots[id].source;
    texture_upload(slots[id].address, pixels, source->width, source->height, source->bits, changes);
}

int fk_palette_create(const void *colors)
{
    if (palette_count == FK_MAX_PALETTES) return FK_NO_TEXTURE;
    u32 address = texture_reserve(1024);
    if (!address) return FK_NO_TEXTURE;
    palettes[palette_count] = address;
    fk_palette_set(palette_count++, colors);
    return palette_count - 1;
}

/* Copied: palettes are small and games build them on the fly. */
void fk_palette_set(int palette, const void *colors)
{
    if (palette >= 0 && palette < FK_MAX_PALETTES) texture_upload(palettes[palette], colors, 16, 16, 32, 1);
}

void fk_texture_use_palette(int id, int palette)
{
    if (id >= 0 && id < slot_count && palette >= 0 && palette < palette_count) slots[id].palette = palettes[palette];
}

u64 texture_tex0(u32 address, u32 palette, int width, int height, int bits, int replaces)
{
    u64 tex0 = (u64)(address / BLOCK) | (u64)buffer_width(width, bits) << 14 | (u64)pixel_format(bits) << 20 |
               (u64)log2_of(width) << 26 | (u64)log2_of(height) << 30 | 1ull << 34 | (u64)replaces << 35;
    if (bits < 32) tex0 |= (u64)(palette / BLOCK) << 37 | 1ull << 61;
    return tex0;
}

u64 texture_tex0_of(int id)
{
    const Slot *slot = &slots[id];
    return texture_tex0(slot->address, slot->palette, slot->source.width, slot->source.height, slot->source.bits, 1);
}

/* The GS picks the level as log2(distance) + bias. Ground seen at a grazing angle shrinks much more in depth than in
   width, so the bias takes the mean of both. */
static float mip_bias(const FkTexture *texture)
{
    if (texture->texels_per_metre <= 0) return 0;
    float eye_height = view.eye.y > .4f ? view.eye.y : .4f;
    float grazing    = 14 / eye_height;
    float stretch    = grazing > 1 ? .5f * log2f(grazing) : 0;
    return log2f(texture->texels_per_metre / view.focal) + stretch - .35f;
}

static void bind_mips(const Slot *slot)
{
    const FkTexture *source = &slot->source;
    u64 levels              = 0;
    for (int level = 0; level < source->mip_levels; level++) {
        u64 width = buffer_width(source->width >> (level + 1), source->bits);
        levels |= ((u64)(slot->mip_address[level] / BLOCK) | width << 14) << (20 * level);
    }
    u64 bias = (u64)((int)(mip_bias(source) * 16) & 0xfff);
    packet_open();
    packet_registers(2);
    packet_register(GS_MIPTBP1_1, levels);
    packet_register(GS_TEX1_1, (u64)source->mip_levels << 2 | 1 << 5 | 5 << 6 | bias << 32);
    packet_close();
}

void texture_bind(int id, int repeats)
{
    const Slot *slot        = &slots[id];
    const FkTexture *source = &slot->source;
    packet_open();
    packet_registers(3);
    packet_register(GS_TEX0_1,
                    texture_tex0(slot->address, slot->palette, source->width, source->height, source->bits, 0));
    packet_register(GS_TEX1_1, 1 << 5 | 1 << 6);
    packet_register(GS_CLAMP_1, repeats ? 0 : 5);
    packet_close();
    if (source->mip_levels) bind_mips(slot);
}

int texture_width(int id)
{
    return slots[id].source.width;
}

int texture_height(int id)
{
    return slots[id].source.height;
}
