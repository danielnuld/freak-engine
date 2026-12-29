/* packet.h: writes the frame's DMA chain. Everything goes through VIF1, so EE triangles and VU1 meshes keep their
   order. Each block is a DMA CNT tag with a DIRECT code; the FLUSH in front lets VU1 finish first. */
#ifndef FREAK_PACKET_H
#define FREAK_PACKET_H

#include <gsKit.h>
#include <tamtypes.h>

typedef struct {
    u64 *cursor;
    u64 *dma_tag, *gif_tag;
    u32 limit; /* last address that may be written */
    int overflowed;
} Packet;

extern Packet packet;

/* DMA tag ids and VIF codes, placed where the hardware expects them. */
#define TAG_CNT               (1ull << 28)
#define TAG_REF               (3ull << 28)
#define TAG_END               (7ull << 28)
#define VIF_FLUSH             0x11000000ull
#define VIF_DIRECT(quadwords) (0x50000000u | (quadwords))

/* Register numbers inside a REGLIST. */
#define REG_RGBAQ 1ull
#define REG_ST    2ull
#define REG_XYZ2  5ull

#define PRIM_LINE     1
#define PRIM_TRIANGLE 3
#define PRIM_FAN      5
#define PRIM_SPRITE   6
#define PRIM_GOURAUD  (1 << 3)
#define PRIM_TEXTURE  (1 << 4)
#define PRIM_ALPHA    (1 << 6)
#define PRIM_UV       (1 << 8)

/* 1 when bytes more fit. Drawing is dropped rather than written past the end. */
static inline int packet_has_room(u32 bytes)
{
    if ((u32)packet.cursor + bytes < packet.limit) return 1;
    packet.overflowed = 1;
    return 0;
}

static inline void packet_open(void)
{
    packet.dma_tag = packet.cursor;
    packet.cursor += 2;
}

static inline void packet_close(void)
{
    u32 quadwords     = ((u32)packet.cursor - (u32)packet.dma_tag) / 16 - 1;
    packet.dma_tag[0] = quadwords | TAG_CNT;
    packet.dma_tag[1] = VIF_FLUSH | (u64)VIF_DIRECT(quadwords) << 32;
}

/* Announces count register writes (packet_register). */
static inline void packet_registers(int count)
{
    packet.cursor[0] = GIF_TAG((u64)count, 1, 0, 0, 0, 1);
    packet.cursor[1] = 0xe;
    packet.cursor += 2;
}

static inline void packet_register(int address, u64 value)
{
    packet.cursor[0] = value;
    packet.cursor[1] = address;
    packet.cursor += 2;
}

/* Sends memory in place, without copying it into the list. */
static inline void packet_reference(const void *data, u32 quadwords, u32 vif_code)
{
    packet.cursor[0] = quadwords | TAG_REF | (u64)((u32)data & 0x1fffffff) << 32;
    packet.cursor[1] = (u64)vif_code << 32;
    packet.cursor += 2;
}

/* A REGLIST whose loop count is known only at the end. */
static inline void packet_list_open(u64 registers, int register_count)
{
    packet.gif_tag   = packet.cursor;
    packet.cursor[0] = GIF_TAG(0ull, 1, 0, 0, 1, (u64)(register_count & 15));
    packet.cursor[1] = registers;
    packet.cursor += 2;
}

static inline void packet_list_close(int loops)
{
    if ((u32)packet.cursor & 8) *packet.cursor++ = 0;
    packet.gif_tag[0] |= (u64)loops;
}

#endif
