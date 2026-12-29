/* audio.c: ps2sdk's audsrv does the playing, but volume orders go through a client of our own: audsrv only offers steps
   of 3 dB, which can be heard, and waits for every answer. */
#include "freak/audio.h"
#include "gfx_internal.h"

#include <audsrv.h>
#include <kernel.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <stdio.h>

enum { MAX_SOUNDS = 128, FULL_VOLUME = 16383 };
enum { ORDER_PLAY = 24, ORDER_VOLUME = 25 }; /* audsrv's own numbers */
enum { BIND_ATTEMPTS = 100, BIND_PAUSE = 200000 };

/* 20 ms. The IOP can be that busy with the memory card. */
#define ANSWER_LIMIT 5900000u
#define REPEAT_GAP   .05f

__asm__(".section .rodata\n"
        ".balign 64\nlibsd_irx: .incbin \"" FREAK_IRX_DIR "/libsd.irx\"\nlibsd_irx_end:\n"
        ".balign 64\naudsrv_irx: .incbin \"" FREAK_IRX_DIR "/audsrv.irx\"\naudsrv_irx_end:\n"
        ".previous\n");
extern char libsd_irx[], libsd_irx_end[], audsrv_irx[], audsrv_irx_end[];

typedef struct {
    u32 offset, size, milliseconds, reserved;
} BankEntry;

typedef struct {
    u32 count, reserved[3];
    BankEntry entries[];
} Bank;

typedef struct {
    int sound, assigned, playing;
    float pan;
    float volume, target, speed;
    int sent; /* last volume the SPU2 got, in 1/256 */
} Loop;

static const Bank *bank;
static audsrv_adpcm_t samples[MAX_SOUNDS];
static float busy_until[FK_VOICES], last_played[MAX_SOUNDS], now;
static Loop loops[FK_LOOPS];
static int ready;

static SifRpcClientData_t client __attribute__((aligned(64)));
static int request[16] __attribute__((aligned(64))), answer[16] __attribute__((aligned(64)));

/* ---- orders ---- */

/* One order at a time. If the IOP takes too long the order is lost, and the next ones do not wait until it answers.
   Returns 1 when it was sent. */
static int send_order(int order, int a, int b, int c)
{
    static int stuck;
    u32 start = clock_cycles();
    while (SifCheckStatRpc(&client)) {
        if (stuck || clock_cycles() - start > ANSWER_LIMIT) {
            stuck = 1;
            return 0;
        }
    }
    stuck      = 0;
    request[0] = a;
    request[1] = b;
    request[2] = c;
    return SifCallRpc(&client, order, SIF_RPC_M_NOWAIT, request, 12, answer, 4, 0, 0) >= 0;
}

static int set_volume(int voice, float volume, float pan)
{
    float left  = pan > 0 ? 1 - pan : 1;
    float right = pan < 0 ? 1 + pan : 1;
    return send_order(ORDER_VOLUME, voice, volume * left * FULL_VOLUME, volume * right * FULL_VOLUME);
}

static int start_voice(int voice, int sound)
{
    return send_order(ORDER_PLAY, voice, (int)&samples[sound], 0);
}

/* ---- start ---- */

static int load_modules(void)
{
    int result = 0;
    sbv_patch_enable_lmb();
    if (SifLoadModule("rom0:LIBSD", 0, NULL) < 0)
        SifExecModuleBuffer(libsd_irx, libsd_irx_end - libsd_irx, 0, NULL, &result);
    int id = SifExecModuleBuffer(audsrv_irx, audsrv_irx_end - audsrv_irx, 0, NULL, &result);
    return id >= 0 && result != 1;
}

/* audsrv_init waits for ever for a module that is not there, so it is looked for first, with a limit. */
static int find_server(void)
{
    for (int i = 0; i < BIND_ATTEMPTS && !client.server; i++) {
        if (SifBindRpc(&client, AUDSRV_IRX, 0) < 0) return 0;
        for (volatile int pause = 0; pause < BIND_PAUSE; pause++)
            ;
    }
    return client.server != 0;
}

int fk_audio_init(const void *data)
{
    bank = data;
    if (bank->count > MAX_SOUNDS || !load_modules() || !find_server() || audsrv_init() || audsrv_adpcm_init()) {
        printf("freak: no sound\n");
        return 0;
    }
    int loaded = 0;
    for (u32 i = 0; i < bank->count; i++) {
        const BankEntry *entry = &bank->entries[i];
        loaded += !audsrv_load_adpcm(&samples[i], (char *)data + entry->offset, entry->size);
        last_played[i] = -1;
    }
    printf("freak: %d of %u sounds loaded\n", loaded, (unsigned)bank->count);
    ready = 1;
    return 1;
}

/* ---- effects ---- */

static int find_free_voice(void)
{
    for (int voice = FK_LOOPS; voice < FK_VOICES; voice++) {
        if (busy_until[voice] <= now) return voice;
    }
    return -1;
}

void fk_audio_play(int sound, float volume, float pan)
{
    if (!ready || (u32)sound >= bank->count || volume <= 0 || now - last_played[sound] < REPEAT_GAP) return;
    int voice = find_free_voice();
    if (voice < 0 || !set_volume(voice, volume, pan) || !start_voice(voice, sound)) return;
    busy_until[voice]  = now + bank->entries[sound].milliseconds * .001f + REPEAT_GAP;
    last_played[sound] = now;
}

void fk_audio_stop_effects(void)
{
    if (!ready) return;
    for (int voice = FK_LOOPS; voice < FK_VOICES; voice++) {
        if (busy_until[voice] > now) set_volume(voice, 0, 0);
        busy_until[voice] = 0;
    }
}

/* ---- loops ---- */

void fk_audio_loop_set(int loop, int sound, float pan)
{
    loops[loop] = (Loop){.sound = sound, .assigned = 1, .pan = pan, .sent = -1};
}

void fk_audio_loop_volume(int loop, float volume, float speed)
{
    loops[loop].target = volume;
    loops[loop].speed  = speed;
}

/* ponytail: a silent loop keeps running, so music comes back where it would be. Rewinding needs the voice switched off
   with sceSdSetSwitch. */
static void update_loop(int voice, float dt)
{
    Loop *loop = &loops[voice];
    if (!loop->assigned) return;
    if (!loop->playing) {
        if (loop->target <= 0 || !set_volume(voice, 0, 0) || !start_voice(voice, loop->sound)) return;
        loop->playing = 1;
    }
    float step = loop->speed * dt;
    float left = loop->target - loop->volume;
    loop->volume += left > step ? step : left < -step ? -step : left;
    int rounded = loop->volume * 256;
    if (rounded != loop->sent && set_volume(voice, rounded ? loop->volume : 0, loop->pan)) loop->sent = rounded;
}

void fk_audio_update(float dt)
{
    now += dt;
    if (!ready) return;
    for (int voice = 0; voice < FK_LOOPS; voice++)
        update_loop(voice, dt);
}
