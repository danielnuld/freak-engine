/* skin.c: skinned meshes, transformed and lit by VU1 (skin.vsm). One pass over the stream draws the colour, the hard
   light over it and the outline. The light comes from a ramp texture indexed by how much a vertex faces the light.

   VU1 data memory: 0..59 bones (4 columns each), 60..63 view projection, 64..67 constants, 68.. two batch buffers. */
#include "gfx_internal.h"
#include "skin_program.h"

#include <math.h>
#include <string.h>

enum { RAMP_WIDTH = 128, RAMP_HEIGHT = 32 };
enum { SETUP_QUADWORDS = 68, BATCH_BASE = 68, BATCH_OFFSET = 478 };
enum { ENTRY_BODY = 0, ENTRY_SHADOW = 4 };

#define VIF1_FBRST                       (*(volatile u32 *)0x10003c10)
#define VIF1_ERR                         (*(volatile u32 *)0x10003c20)
#define VIF_STCYCL_1_1                   0x01000101ull
#define VIF_UNPACK_V4_32(address, count) (0x6c000000u | (count) << 16 | (address))
#define VIF_MSCAL(address)               (0x14000000u | (address))

#define SHADOW_COLOR  0x40180414u
#define OUTLINE_COLOR 0x8016060eu
/* Back faces shrink a little when there is no outline: they end up hidden inside the body. */
#define NO_OUTLINE -.004f

static u8 ramp[RAMP_WIDTH * RAMP_HEIGHT * 4] __attribute__((aligned(64)));

static float smooth(float from, float to, float x)
{
    x = (x - from) / (to - from);
    x = x < 0 ? 0 : x > 1 ? 1 : x;
    return x * x * (3 - 2 * x);
}

/* RGB is added and alpha multiplies what is already drawn: cold soft shadows, warm highlights. */
static void paint_ramp(void)
{
    for (int i = 0; i < RAMP_WIDTH * RAMP_HEIGHT; i++) {
        float facing    = (i % RAMP_WIDTH + .5f) / RAMP_WIDTH * 1.6f - .6f;
        float lit       = smooth(-.18f, .46f, facing);
        float shade     = 1 - lit;
        float highlight = smooth(.62f, .98f, facing);
        float keep      = (.54f + .46f * lit) * (1 - .24f * smooth(-.05f, -.55f, facing));
        u8 *pixel       = ramp + i * 4;
        pixel[0]        = 9 * shade + 24 * highlight;
        pixel[1]        = 5 * shade + 21 * highlight;
        pixel[2]        = 22 * shade + 15 * highlight;
        pixel[3]        = 128 * keep + .5f;
    }
}

/* The second drawing context belongs to the light pass and only skinned meshes use it. */
static void set_light_context(void)
{
    u32 address = texture_reserve(texture_footprint(RAMP_WIDTH, RAMP_HEIGHT, 32));
    texture_upload(address, ramp, RAMP_WIDTH, RAMP_HEIGHT, 32, 0);
    packet_open();
    packet_registers(3);
    packet_register(GS_TEX0_2, texture_tex0(address, 0, RAMP_WIDTH, RAMP_HEIGHT, 32, 1));
    packet_register(GS_TEX1_2, 1 << 5 | 1 << 6);
    packet_register(GS_CLAMP_2, 1);
    packet_close();
}

/* Runs on every change of video mode, with the list just started. */
void skin_upload_program(void)
{
    VIF1_FBRST = 1;
    VIF1_ERR   = 2;
    asm volatile("sync.l");
    packet.cursor[0] = SKIN_PROGRAM_SIZE / 2 | TAG_CNT;
    packet.cursor[1] = 0x10000000ull | (u64)(0x4a000000u | (SKIN_PROGRAM_SIZE & 255) << 16) << 32;
    packet.cursor += 2;
    memcpy(packet.cursor, skin_program, SKIN_PROGRAM_SIZE * 8);
    packet.cursor += SKIN_PROGRAM_SIZE;
    packet.cursor[0] = TAG_CNT;
    packet.cursor[1] = 0x03000000ull | BATCH_BASE | (u64)(0x02000000u | BATCH_OFFSET) << 32;
    packet.cursor += 2;
    paint_ramp();
    set_light_context();
}

static void write_constants(float *out, float outline)
{
    /* The light is scaled so that facing -0.6..1 covers the ramp. */
    const float light_scale   = .5625f;
    const float constants[16] = {GUARD_BAND,
                                 GUARD_BAND,
                                 view.depth_scale / 16,
                                 0,
                                 GS_CENTER,
                                 GS_CENTER,
                                 view.depth_offset / 16,
                                 32768,
                                 1e6f,
                                 1e6f,
                                 screen.depth_max / 16,
                                 64,
                                 light.x * light_scale,
                                 light.y * light_scale,
                                 light.z * light_scale,
                                 outline};
    memcpy(out, constants, sizeof constants);
}

/* Bones, camera and constants, and the program left waiting for its first batch. */
static void start_program(const FkMat4 *bones, int bone_count, int entry, float outline)
{
    const FkMat4 *projection = entry == ENTRY_SHADOW ? &view.shadow : &view.view_projection;
    packet.cursor[0]         = (SETUP_QUADWORDS + 1) | TAG_CNT;
    packet.cursor[1]         = VIF_FLUSH | VIF_STCYCL_1_1 << 32;
    packet.cursor[2]         = 0;
    packet.cursor[3]         = (u64)VIF_UNPACK_V4_32(0, SETUP_QUADWORDS) << 32;
    float *data              = (float *)(packet.cursor + 4);
    memcpy(data, bones, bone_count * sizeof *bones);
    memcpy(data + FK_MAX_BONES * 16, projection, sizeof *projection);
    write_constants(data + FK_MAX_BONES * 16 + 16, outline);

    packet.cursor    = (u64 *)(data + SETUP_QUADWORDS * 4);
    packet.cursor[0] = TAG_CNT;
    packet.cursor[1] = (u64)VIF_MSCAL(entry) << 32;
    packet.cursor += 2;
}

/* The stream carries its own MSCNT codes. The FLUSH matters: VIF1 does not wait for the packet VU1 is still sending,
   and the next mesh would overwrite it. */
static void send_stream(const FkSkinMesh *mesh)
{
    packet_reference(mesh->stream, mesh->quadwords, VIF_FLUSH);
    triangle_count += mesh->triangles;
}

static int can_draw(const FkSkinMesh *mesh, int bone_count)
{
    return mesh->quadwords && bone_count <= FK_MAX_BONES && packet_has_room(SETUP_QUADWORDS * 16 + 512);
}

void fk_draw_skinned(const FkSkinMesh *mesh, int texture, const FkMat4 *bones, int bone_count, float outline)
{
    if (texture == FK_NO_TEXTURE || !can_draw(mesh, bone_count)) return;
    packet_open();
    packet_registers(4);
    packet_register(GS_TEX0_1, texture_tex0_of(texture));
    packet_register(GS_TEX1_1, 1 << 5 | 1 << 6);
    packet_register(GS_CLAMP_1, 5);
    packet_register(GS_RGBAQ, OUTLINE_COLOR | 0x3f800000ull << 32);
    packet_close();
    start_program(bones, bone_count, ENTRY_BODY, outline > 0 ? outline : NO_OUTLINE);
    send_stream(mesh);
}

void fk_draw_skinned_shadow(const FkSkinMesh *mesh, const FkMat4 *bones, int bone_count)
{
    if (!can_draw(mesh, bone_count)) return;
    packet_open();
    packet_registers(5);
    packet_register(GS_TEST_1, gs_test(1, 0, 1));
    packet_register(GS_ALPHA_1, gs_blend(BLEND_ALPHA));
    packet_register(GS_ZBUF_1, gs_depth(0));
    packet_register(GS_RGBAQ, SHADOW_COLOR);
    packet_register(GS_TEXFLUSH, 0);
    packet_close();
    start_program(bones, bone_count, ENTRY_SHADOW, 0);
    send_stream(mesh);
    set_default_state(1);
}
