/* A jelly figure on a chequered ground. It uses each part of the engine once, in the order a game would:
   left stick moves, right stick turns the camera, cross jumps, triangle changes the video mode, start saves the jump
   count. Until somebody touches the pad the figure walks in circles by itself. */
#include <freak/audio.h>
#include <freak/embed.h>
#include <freak/gfx.h>
#include <freak/pad.h>
#include <freak/save.h>
#include <freak/system.h>

#include <math.h>
#include <stdio.h>

FK_EMBED(ground_file, "out/ground.tex");
FK_EMBED(skin_file, "out/body.tex");
FK_EMBED(body_file, "out/body.skin");
FK_EMBED(sounds_file, "out/sounds.bin");
FK_EMBED(icon_file, "out/jelly.icn");
FK_EMBED(icon_sys_file, "out/icon.sys");

enum { SOUND_JUMP, SOUND_LAND, SOUND_TUNE }; /* the order in make_assets.py */
enum { BONES = 3, TILES = 12, TRAIL = 12 };

#define GROUND_SIZE 48.f
#define GRAVITY     14.f
#define JUMP_SPEED  5.5f
#define WALK_SPEED  4.f
#define BONE_LENGTH .6f

typedef struct {
    FkVec3 position;
    float vertical_speed, heading;
    float lean, lean_speed; /* a spring: the body arrives late */
    FkVec3 trail[TRAIL];
} Figure;

static int ground_texture, skin_texture;
static FkSkinMesh body;
static FkVertex ground[TILES * TILES * 6];
static Figure figure = {.heading = .6f}; /* facing the camera */
static struct {
    int jumps;
} progress;
static float camera_turn = .6f;

/* ---- set-up ---- */

/* Small tiles: the GS keeps few bits for a repeated texture coordinate, and the real one does not forgive large ones.
 */
static void build_ground(void)
{
    static const float corners[6][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
    const float tile                 = GROUND_SIZE / TILES;
    FkVertex *vertex                 = ground;
    for (int i = 0; i < TILES * TILES * 6; i++, vertex++) {
        const float *corner = corners[i % 6];
        int column = i / 6 % TILES, row = i / 6 / TILES;
        *vertex = (FkVertex){.x     = (column + corner[0]) * tile - GROUND_SIZE / 2,
                             .z     = (row + corner[1]) * tile - GROUND_SIZE / 2,
                             .color = FK_RGBA(128, 128, 128, 128),
                             .s     = corner[0] * tile / 8 + column % 2 * tile / 8,
                             .t     = corner[1] * tile / 8 + row % 2 * tile / 8};
    }
}

/* Also after every change of video mode, which empties the video memory. */
static void load_textures(void)
{
    FkTexture ground_pixels = fk_texture_from(ground_file), skin_pixels = fk_texture_from(skin_file);
    ground_texture = fk_texture_create(&ground_pixels);
    skin_texture   = fk_texture_create(&skin_pixels);
}

/* ---- the save ---- */

static void start_saves(void)
{
    static FkSaveConfig config = {
        .folder    = "/FREAKHELLO",
        .copies    = {"jumps0.bin", "jumps1.bin"},
        .icon_name = "jelly.icn",
        .icon_sys  = icon_sys_file,
        .icon      = icon_file,
        .magic     = 0x4f4c4548,
        .version   = 1,
        .size      = sizeof progress,
    };
    config.icon_size = icon_file_end - icon_file;
    fk_save_init(&config);
    fk_save_load();
}

/* What was jumped while the card was being read counts too. */
static void update_saves(float dt)
{
    static FkSaveState previous;
    FkSaveState state = fk_save_update(dt);
    if (state == FK_SAVE_LOADED && previous == FK_SAVE_LOADING) progress.jumps += *(const int *)fk_save_data();
    previous = state;
}

static const char *save_text(void)
{
    static const char *const texts[] = {
        [FK_SAVE_IDLE]        = "",
        [FK_SAVE_EMPTY]       = "start to save",
        [FK_SAVE_LOADING]     = "loading",
        [FK_SAVE_STORING]     = "saving",
        [FK_SAVE_LOADED]      = "loaded",
        [FK_SAVE_STORED]      = "saved",
        [FK_SAVE_NO_CARD]     = "no card",
        [FK_SAVE_UNFORMATTED] = "not formatted",
        [FK_SAVE_FULL]        = "card full",
        [FK_SAVE_DAMAGED]     = "damaged save",
        [FK_SAVE_ERROR]       = "card error",
        [FK_SAVE_REFUSED]     = "",
    };
    return texts[fk_save_update(0)];
}

/* ---- the figure ---- */

static void jump(void)
{
    progress.jumps++;
    figure.vertical_speed = JUMP_SPEED;
    fk_audio_play(SOUND_JUMP, .8f, 0);
}

static void land(void)
{
    figure.position.y = figure.vertical_speed = 0;
    fk_audio_play(SOUND_LAND, .8f, 0);
    fk_pad_rumble(0, .6f, .12f);
}

static void update_trail(void)
{
    for (int i = TRAIL - 1; i > 0; i--)
        figure.trail[i] = figure.trail[i - 1];
    figure.trail[0] = figure.position;
    figure.trail[0].y += .25f;
}

static void update_figure(float move_x, float move_y, int wants_jump, float dt)
{
    float amount = sqrtf(move_x * move_x + move_y * move_y);
    if (amount > .1f) {
        /* Stick up is away from the camera. */
        figure.heading = atan2f(move_x, move_y) + camera_turn + (float)M_PI;
        figure.position.x += sinf(figure.heading) * amount * WALK_SPEED * dt;
        figure.position.z += cosf(figure.heading) * amount * WALK_SPEED * dt;
    }
    int on_ground = figure.position.y <= 0;
    if (on_ground && wants_jump) jump();
    figure.vertical_speed -= GRAVITY * dt;
    figure.position.y += figure.vertical_speed * dt;
    if (figure.position.y <= 0) {
        if (!on_ground) land();
        figure.position.y = figure.vertical_speed = 0;
    }
    float wanted = amount * .35f;
    figure.lean_speed += ((wanted - figure.lean) * 90 - figure.lean_speed * 7) * dt;
    figure.lean += figure.lean_speed * dt;
    update_trail();
}

/* Each bone turns a little more than the one below. The mesh was made standing, so a bone's matrix takes its joint to
   the origin, turns it and puts it at the end of the bone below. */
static void pose(FkMat4 bones[BONES])
{
    float sin_y = sinf(figure.heading), cos_y = cosf(figure.heading);
    FkVec3 joint = figure.position;
    for (int i = 0; i < BONES; i++) {
        float bend  = figure.lean * i;
        float sin_x = sinf(bend), cos_x = cosf(bend);
        FkVec3 up   = {sin_y * sin_x, cos_x, cos_y * sin_x};
        float below = i * BONE_LENGTH;
        bones[i]    = (FkMat4){{cos_y, 0, -sin_y, 0, up.x, up.y, up.z, 0, sin_y * cos_x, -sin_x, cos_y * cos_x, 0,
                                joint.x - up.x * below, joint.y - up.y * below, joint.z - up.z * below, 1}};
        joint = (FkVec3){joint.x + up.x * BONE_LENGTH, joint.y + up.y * BONE_LENGTH, joint.z + up.z * BONE_LENGTH};
    }
}

/* ---- drawing ---- */

static void look_at_figure(void)
{
    const float distance = 7;
    FkVec3 p             = figure.position;
    fk_camera_set(&(FkCamera){
        .eye    = {p.x + sinf(camera_turn) * distance, 3.2f, p.z + cosf(camera_turn) * distance},
        .target = {p.x, 1, p.z},
        .fov    = .9f,
    });
}

static void draw_trail(void)
{
    for (int i = 0; i < TRAIL - 1; i++) {
        int alpha = 0x60 * (TRAIL - 1 - i) / TRAIL;
        fk_draw_ribbon(figure.trail[i], figure.trail[i + 1], .1f, .1f, FK_RGBA(255, 176, 66, alpha),
                       FK_RGBA(255, 176, 66, alpha));
    }
}

static void draw_status(void)
{
    static const char *const names[] = {"480i", "480p", "720p"};
    char line[96];
    snprintf(line, sizeof line, "%s  %d triangles  %d%% on time  %d jumps  %s", names[fk_video_mode()],
             fk_frame_triangles(), fk_quality_smoothness(), progress.jumps, save_text());
    fk_rect(0, 408, FK_SCREEN_WIDTH, 40, FK_RGBA(20, 14, 34, 0x60));
    fk_text(line, 28, 421, 10, FK_RGBA(255, 255, 255, 0x80));
    fk_text("FREAK ENGINE", 28, 24, 22, FK_RGBA(255, 176, 66, 0x80));
    fk_disc(604, 36, 12, FK_RGBA(255, 122, 47, 0x80));
}

static void draw(void)
{
    static FkMat4 bones[BONES];
    pose(bones);
    fk_frame_begin(FK_RGBA(96, 168, 214, 0x80));
    look_at_figure();
    fk_draw_triangles(ground, TILES * TILES * 2, ground_texture, FK_OPAQUE);
    fk_draw_skinned_shadow(&body, bones, BONES);
    fk_draw_skinned(&body, skin_texture, bones, BONES, .012f);
    draw_trail();
    fk_antialias();
    draw_status();
    fk_frame_end();
}

/* ---- main ---- */

static void next_video_mode(void)
{
    fk_video_set_mode((fk_video_mode() + 1) % FK_VIDEO_MODES);
    load_textures();
    fk_quality_reset();
}

static int is_touched(const FkPad *pad)
{
    return pad->pressed || pad->left_x || pad->left_y || pad->right_x || pad->right_y;
}

static void update(float dt, float time)
{
    static int played;
    const FkPad *pad = fk_pad(0);
    played |= is_touched(pad);
    if (!played) {
        update_figure(.45f * cosf(time), -.45f * sinf(time), fmodf(time, 3) < .05f, dt);
        return;
    }
    camera_turn -= pad->right_x * 2 * dt;
    update_figure(pad->left_x, pad->left_y, pad->pressed & FK_CROSS, dt);
    if (pad->pressed & FK_START) fk_save_store(&progress);
    if (pad->pressed & FK_TRIANGLE) next_video_mode();
}

int main(int argc, char **argv)
{
    fk_system_init(argc, argv);
    fk_gfx_init();
    fk_pad_init();
    fk_audio_init(sounds_file);
    fk_audio_loop_set(0, SOUND_TUNE, 0);
    fk_audio_loop_volume(0, .3f, .5f);
#ifdef START_MODE
    fk_video_set_mode(START_MODE);
#endif
    start_saves();
    build_ground();
    load_textures();
    body = fk_skin_mesh_from(body_file);

    for (float time = 0;;) {
        float dt = fk_system_frame_time(.05f);
        time += dt;
        fk_pad_update(dt);
        update(dt, time);
        update_saves(dt);
        fk_audio_update(dt);
        draw();
    }
}
