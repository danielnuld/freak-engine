/* video.c: output modes and the life of a frame. gsKit sets the mode and hands out the frame buffers; from there on
   the lists are ours. */
#include "gfx_internal.h"
#include "quality.h"

#include <dmaKit.h>
#include <kernel.h>
#include <malloc.h>
#include <stdio.h>

enum { LIST_SIZE = 3 * 1024 * 1024, LIST_MARGIN = 32 * 1024, UNCACHED = 0x30000000 };
enum { CSR_FINISH = 2, CSR_HSYNC = 4, CSR_VSYNC = 8, CHCR_BUSY = 0x100, CHCR_START_CHAIN = 0x145 };

#define EE_CLOCK   294912000.f
#define FIELD_RATE 59.94f

#define VIF1_CHCR       (*(volatile u32 *)0x10009000)
#define VIF1_QWC        (*(volatile u32 *)0x10009020)
#define VIF1_TADR       (*(volatile u32 *)0x10009030)
#define GS_CSR_REGISTER (*(volatile u64 *)0x12001000)
#define GS_DISPLAY_1    (*(volatile u64 *)0x12000070)
#define GS_DISPLAY_2    (*(volatile u64 *)0x12000090)

typedef struct {
    int mode, interlace, field;
    int height;
    int color_format, depth_format;
    int copies_out;
    float aspect;
} ModeInfo;

static const ModeInfo modes[FK_VIDEO_MODES] = {
    [FK_VIDEO_480I] = {GS_MODE_NTSC, GS_INTERLACED, GS_FIELD, 448, GS_PSM_CT32, GS_PSMZ_24, 1, 1},
    [FK_VIDEO_480P] = {GS_MODE_DTV_480P, GS_NONINTERLACED, GS_FRAME, 448, GS_PSM_CT32, GS_PSMZ_24, 1, 1},
    [FK_VIDEO_720P] = {GS_MODE_DTV_720P, GS_NONINTERLACED, GS_FRAME, 720, GS_PSM_CT16S, GS_PSMZ_16S, 0, .75f},
};

Packet packet;
Screen screen;
int triangle_count;

static GSGLOBAL *gs;
static u8 *lists[2];
static int list_index;
static int drawing;   /* a list is on its way */
static u32 kicked_at; /* clock when it left */
static int antialiases = 1;
static int forced;

u32 clock_cycles(void)
{
    u32 cycles;
    asm volatile("mfc0 %0,$9" : "=r"(cycles));
    return cycles;
}

/* ---- GS register values ---- */

/* once: draws only where the destination alpha is still low, so overlapping shadows do not get darker. */
u64 gs_test(int depth, int alpha, int once)
{
    u64 alpha_test = alpha ? 1ull | 6ull << 1 | 0x30ull << 4 : 0;
    u64 dest_test  = once ? 1ull << 14 | 1ull << 15 : 0;
    return alpha_test | dest_test | 1ull << 16 | (depth ? 2ull : 1ull) << 17;
}

u64 gs_depth(int writes)
{
    return (u64)(screen.depth / 8192) | (u64)(screen.depth_format & 15) << 24 | (writes ? 0ull : 1ull << 32);
}

/* BLEND_SHADE multiplies what is there by the source alpha and adds the source colour: hard light in one pass. */
u64 gs_blend(BlendMode mode)
{
    if (mode == BLEND_SHADE) return 1ull | 2ull << 2;
    return 1ull << 2 | 1ull << 6;
}

static u64 gs_frame(u32 address, int format)
{
    return (u64)(address / 8192) | 10ull << 16 | (u64)format << 24;
}

void set_default_state(int writes_depth)
{
    packet_open();
    packet_registers(4);
    packet_register(GS_FBA_1, 0);
    packet_register(GS_TEST_1, gs_test(1, 0, 0));
    packet_register(GS_ALPHA_1, gs_blend(BLEND_ALPHA));
    packet_register(GS_ZBUF_1, gs_depth(writes_depth));
    packet_close();
}

void fk_depth_write(int enabled)
{
    set_default_state(enabled);
}

/* ---- modes ---- */

static void wait_for_drawing(void)
{
    if (!drawing) return;
    while (VIF1_CHCR & CHCR_BUSY)
        ;
    while (!(GS_CSR_REGISTER & CSR_FINISH))
        ;
}

static void start_list(void)
{
    packet.cursor = (u64 *)((u32)lists[list_index] | UNCACHED);
    packet.limit  = (u32)packet.cursor + LIST_SIZE - LIST_MARGIN;
}

/* Lines between two vertical syncs: about 262 in 480i and 525 in 480p. */
static int count_lines(void)
{
    int lines = 0, syncs = 0;
    GS_CSR_REGISTER = CSR_VSYNC | CSR_HSYNC;
    for (int spin = 0; spin < 40000000 && syncs < 2; spin++) {
        u64 status = GS_CSR_REGISTER;
        if (status & CSR_HSYNC) {
            GS_CSR_REGISTER = CSR_HSYNC;
            lines += syncs == 1;
        }
        if (status & CSR_VSYNC) {
            GS_CSR_REGISTER = CSR_VSYNC;
            syncs++;
        }
    }
    return syncs < 2 ? 0 : lines;
}

static void set_up_gskit(const ModeInfo *info)
{
    gs->Mode            = info->mode;
    gs->Interlace       = info->interlace;
    gs->Field           = info->field;
    gs->Width           = FK_SCREEN_WIDTH;
    gs->Height          = info->height;
    gs->PSM             = info->color_format;
    gs->PSMZ            = info->depth_format;
    gs->ZBuffering      = GS_SETTING_ON;
    gs->DoubleBuffering = info->copies_out ? GS_SETTING_OFF : GS_SETTING_ON;
    gs->PrimAlphaEnable = GS_SETTING_ON;
    gs->ActiveBuffer    = 0;
    gs->FirstFrame      = GS_SETTING_ON;
    gsKit_vram_clear(gs);
    gsKit_init_screen(gs);
}

void fk_video_set_mode(FkVideoMode mode)
{
    if (forced) mode = FK_VIDEO_480I;
    const ModeInfo *info = &modes[mode];
    wait_for_drawing();
    drawing = 0;
    set_up_gskit(info);

    screen.mode         = mode;
    screen.width        = FK_SCREEN_WIDTH;
    screen.height       = info->height;
    screen.color_format = info->color_format;
    screen.depth_format = info->depth_format;
    screen.copies_out   = info->copies_out;
    screen.depth_max    = info->copies_out ? 16777000.f : 65000.f;
    screen.frame[0]     = gs->ScreenBuffer[0];
    screen.frame[1] = info->copies_out ? gsKit_vram_alloc(gs, FK_SCREEN_WIDTH * info->height * 2, GSKIT_ALLOC_SYSBUFFER)
                                       : gs->ScreenBuffer[1];
    screen.target   = screen.frame[0];
    screen.depth    = gs->ZBuffer;

    texture_memory_reset(gs->CurrentPointer);
    list_index = 0;
    start_list();
    skin_upload_program();
    texture_memory_pin();
}

FkVideoMode fk_video_mode(void)
{
    return screen.mode;
}

int fk_video_is_forced(void)
{
    return forced;
}

float fk_video_aspect(void)
{
    return modes[screen.mode].aspect;
}

void fk_gfx_init(void)
{
    gs = gsKit_init_global();
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8,
                1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_VIF1);
    for (int i = 0; i < 2; i++) {
        lists[i] = memalign(64, LIST_SIZE);
        SyncDCache(lists[i], lists[i] + LIST_SIZE);
    }
    fk_video_set_mode(FK_VIDEO_480I);
    /* Some loaders (Neutrino's GSM) turn 480i into 480p. Asking for another mode there loses the picture. */
    forced = count_lines() > 400;
}

/* ---- frame ---- */

/* A sprite over the whole screen, textured by texel coordinates moved by offset (in 1/16 of a texel). */
static void full_screen_copy(int offset)
{
    float left = GS_CENTER - screen.width / 2, top = GS_CENTER - screen.height / 2;
    packet_register(GS_UV, offset | offset << 16);
    packet_register(GS_XYZ2, gs_xy(left, top));
    packet_register(GS_UV, (screen.width * 16 + offset) | (u64)(screen.height * 16 + offset) << 16);
    packet_register(GS_XYZ2, gs_xy(left + screen.width, top + screen.height));
}

static u64 dither_matrix(void)
{
    static const s8 pattern[16] = {-4, 2, -3, 3, 0, -2, 1, -1, -3, 3, -4, 2, 1, -1, 0, -2};
    u64 matrix                  = 0;
    for (int i = 0; i < 16; i++)
        matrix |= (u64)(pattern[i] & 7) << (i * 4);
    return matrix;
}

static void set_frame_registers(void)
{
    u64 left = (GS_CENTER - screen.width / 2) * 16, top = (GS_CENTER - screen.height / 2) * 16;
    u64 offset = left | top << 32;
    u64 clip   = (u64)(screen.width - 1) << 16 | (u64)(screen.height - 1) << 48;
    packet_open();
    packet_registers(11);
    packet_register(GS_XYOFFSET_1, offset);
    packet_register(GS_XYOFFSET_2, offset);
    packet_register(GS_SCISSOR_1, clip);
    packet_register(GS_SCISSOR_2, clip);
    packet_register(GS_COLCLAMP, 1);
    packet_register(GS_TEXA, 0x80ull << 32);
    packet_register(GS_FBA_1, 0);
    packet_register(GS_PABE, 0);
    packet_register(GS_PRMODECONT, 1);
    packet_register(GS_DIMX, dither_matrix());
    packet_register(GS_DTHE, 1);
    packet_close();
}

/* The previous 32-bit frame goes to the visible 16-bit buffer. It happens right after the vertical sync. */
static void copy_previous_frame_out(void)
{
    packet_open();
    packet_registers(11);
    packet_register(GS_TEXFLUSH, 0);
    packet_register(GS_FRAME_1, gs_frame(screen.frame[1], GS_PSM_CT16S));
    packet_register(GS_ZBUF_1, gs_depth(0));
    packet_register(GS_TEST_1, gs_test(0, 0, 0));
    packet_register(GS_TEX0_1, (u64)(screen.target / 256) | 10ull << 14 | 10ull << 26 | 9ull << 30 | 1ull << 35);
    packet_register(GS_TEX1_1, 0);
    packet_register(GS_PRIM, PRIM_SPRITE | PRIM_TEXTURE | PRIM_UV);
    full_screen_copy(8);
    packet_close();
}

static void clear_screen(FkColor background)
{
    float left = GS_CENTER - screen.width / 2, top = GS_CENTER - screen.height / 2;
    packet_open();
    packet_registers(12);
    packet_register(GS_DTHE, !screen.copies_out);
    packet_register(GS_FRAME_1, gs_frame(screen.target, screen.color_format));
    packet_register(GS_FRAME_2, gs_frame(screen.target, screen.color_format));
    packet_register(GS_ZBUF_2, gs_depth(0));
    packet_register(GS_TEST_2, gs_test(1, 0, 0));
    packet_register(GS_ALPHA_2, gs_blend(BLEND_SHADE));
    packet_register(GS_ZBUF_1, gs_depth(1));
    packet_register(GS_TEST_1, gs_test(0, 0, 0));
    packet_register(GS_PRIM, PRIM_SPRITE);
    packet_register(GS_RGBAQ, background | 0x80000000u);
    packet_register(GS_XYZ2, gs_xy(left, top));
    packet_register(GS_XYZ2, gs_xy(left + screen.width, top + screen.height));
    packet_close();
}

void fk_frame_begin(FkColor background)
{
    triangle_count = 0;
    set_frame_registers();
    if (screen.copies_out && drawing) copy_previous_frame_out();
    clear_screen(background);
    set_default_state(1);
}

static void show(u32 address, int format)
{
    u64 display  = (u64)(address / 8192) | 10ull << 9 | (u64)format << 15;
    GS_DISPLAY_1 = display;
    GS_DISPLAY_2 = display;
}

static void show_finished_frame(void)
{
    if (screen.copies_out)
        show(screen.frame[1], GS_PSM_CT16S);
    else if (drawing)
        show(screen.target == screen.frame[0] ? screen.frame[1] : screen.frame[0], screen.color_format);
}

static void close_list(void)
{
    packet_open();
    packet_registers(1);
    packet_register(GS_FINISH, 0);
    packet_close();
    packet.cursor[0] = TAG_END;
    packet.cursor[1] = 0;
    packet.cursor += 2;
    asm volatile("sync.l");
    if (packet.overflowed) {
        packet.overflowed = 0;
        printf("freak: the frame did not fit in its list, part of it was not drawn\n");
    }
}

static void kick_list(void)
{
    GS_CSR_REGISTER = CSR_FINISH;
    VIF1_QWC        = 0;
    VIF1_TADR       = (u32)lists[list_index];
    asm volatile("sync.l");
    kicked_at = clock_cycles();
    VIF1_CHCR = CHCR_START_CHAIN;
    drawing   = 1;
}

void fk_frame_end(void)
{
    close_list();
    if (drawing) {
        wait_for_drawing();
        quality_step((clock_cycles() - kicked_at) / (EE_CLOCK / FIELD_RATE));
        gsKit_vsync_wait();
    }
    show_finished_frame();
    kick_list();

    list_index ^= 1;
    if (!screen.copies_out) screen.target = screen.target == screen.frame[0] ? screen.frame[1] : screen.frame[0];
    start_list();
}

int fk_frame_triangles(void)
{
    return triangle_count;
}

/* ---- antialiasing ---- */

void fk_antialias_enable(int enabled)
{
    antialiases = enabled;
}

static u64 screen_as_texture(u32 address)
{
    return (u64)(address / 256) | 10ull << 14 | (u64)screen.color_format << 20 | 10ull << 26 | 10ull << 30 | 1ull << 35;
}

/* Each pixel is mixed with the mean of itself, its right neighbour and the two below. The copy it reads lives in the
   depth buffer: same size, no longer needed (2D always passes the test) and cleared by the next frame. */
void fk_antialias(void)
{
    enum { MIX = 88, HALF_TEXEL = 8, NEXT_TEXEL = 16 };
    if (!antialiases || fk_quality_level() > 1) return;
    packet_open();
    packet_registers(14);
    packet_register(GS_ZBUF_1, gs_depth(0));
    packet_register(GS_TEST_1, gs_test(0, 0, 0));
    packet_register(GS_CLAMP_1, 5);
    packet_register(GS_RGBAQ, 0x80808080u | 0x3f800000ull << 32);
    packet_register(GS_TEXFLUSH, 0);
    packet_register(GS_DTHE, 0);
    packet_register(GS_FRAME_1, gs_frame(screen.depth, screen.color_format));
    packet_register(GS_TEX0_1, screen_as_texture(screen.target));
    packet_register(GS_TEX1_1, 0);
    packet_register(GS_PRIM, PRIM_SPRITE | PRIM_TEXTURE | PRIM_UV);
    full_screen_copy(HALF_TEXEL);
    packet_close();

    packet_open();
    packet_registers(14);
    packet_register(GS_TEXFLUSH, 0);
    packet_register(GS_DTHE, !screen.copies_out);
    packet_register(GS_FRAME_1, gs_frame(screen.target, screen.color_format));
    packet_register(GS_CLAMP_1, 2 | 2 << 2 | (u64)(screen.width - 1) << 14 | (u64)(screen.height - 1) << 34);
    packet_register(GS_TEX0_1, screen_as_texture(screen.depth));
    packet_register(GS_TEX1_1, 1 << 5 | 1 << 6);
    packet_register(GS_ALPHA_1, 1ull << 2 | 2ull << 4 | 1ull << 6 | (u64)MIX << 32);
    packet_register(GS_PRIM, PRIM_SPRITE | PRIM_TEXTURE | PRIM_ALPHA | PRIM_UV);
    full_screen_copy(NEXT_TEXEL);
    packet_register(GS_TEXFLUSH, 0);
    packet_register(GS_CLAMP_1, 5);
    packet_close();
    set_default_state(0);
}
