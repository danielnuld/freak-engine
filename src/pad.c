/* pad.c: DualShock 2 through rom0:XPADMAN. The plain pair (SIO2MAN, PADMAN) hangs on a real console when the game is
   booted by Neutrino, which keeps a storage driver on the same bus. */
#include "freak/pad.h"

#include <libpad.h>
#include <loadfile.h>
#include <string.h>

enum { ANALOG_MODE = 7 };
#define DEAD_ZONE_SQUARED .06f

/* A pad is set up one request at a time, each when the previous one is done. */
typedef enum { SETUP_MODE, SETUP_ACTUATORS, SETUP_DONE } Setup;

typedef struct {
    FkPad pad;
    Setup setup;
    float rumble_time, rumble_strength;
    int motor; /* what the pad is doing now */
} Port;

static Port ports[FK_PADS];
static char buffers[FK_PADS][256] __attribute__((aligned(64)));

int fk_pad_init(void)
{
    if (SifLoadModule("rom0:XSIO2MAN", 0, NULL) < 0 || SifLoadModule("rom0:XPADMAN", 0, NULL) < 0) return 0;
    padInit(0);
    for (int port = 0; port < FK_PADS; port++)
        padPortOpen(port, 0, buffers[port]);
    return 1;
}

/* Returns 1 while a request is on its way. */
static int set_up(int port)
{
    Port *p = &ports[port];
    if (p->setup == SETUP_MODE) {
        p->setup = SETUP_ACTUATORS;
        if (padInfoMode(port, 0, PAD_MODETABLE, -1) > 0) {
            padSetMainMode(port, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
            return 1;
        }
    }
    if (p->setup == SETUP_ACTUATORS) {
        p->setup = SETUP_DONE;
        if (padInfoAct(port, 0, -1, 0) > 0) {
            static char both_motors[6] = {0, 1, -1, -1, -1, -1};
            padSetActAlign(port, 0, both_motors);
            return 1;
        }
    }
    return 0;
}

static void read_stick(u8 horizontal, u8 vertical, float *x, float *y)
{
    float right = (horizontal - 128) / 127.f, up = (128 - vertical) / 127.f;
    int resting = right * right + up * up <= DEAD_ZONE_SQUARED;
    *x          = resting ? 0 : right;
    *y          = resting ? 0 : up;
}

static void read_buttons(int port)
{
    struct padButtonStatus status;
    if (!padRead(port, 0, &status)) return;
    FkPad *pad    = &ports[port].pad;
    u16 before    = pad->held;
    pad->held     = 0xffff ^ status.btns;
    pad->pressed  = pad->held & ~before;
    pad->released = before & ~pad->held;
    pad->analog   = status.mode >> 4 == ANALOG_MODE;
    if (pad->analog) {
        read_stick(status.ljoy_h, status.ljoy_v, &pad->left_x, &pad->left_y);
        read_stick(status.rjoy_h, status.rjoy_v, &pad->right_x, &pad->right_y);
    } else {
        pad->left_x = pad->left_y = pad->right_x = pad->right_y = 0;
    }
}

/* If the pad does not take the order it is repeated on the next frame. */
static void drive_motor(int port, float dt)
{
    static char order[FK_PADS][6];
    Port *p = &ports[port];
    p->rumble_time -= dt;
    int motor = p->rumble_time > 0 ? (int)(p->rumble_strength * 255) : 0;
    if (p->setup != SETUP_DONE || motor == p->motor) return;
    memset(order[port], 0, sizeof order[port]);
    order[port][1] = motor;
    if (padSetActDirect(port, 0, order[port])) p->motor = motor;
}

static void update_port(int port, float dt)
{
    Port *p   = &ports[port];
    int state = padGetState(port, 0);
    if (state == PAD_STATE_DISCONN) {
        memset(p, 0, sizeof *p);
        return;
    }
    p->pad.pressed = p->pad.released = 0;
    if (state != PAD_STATE_STABLE && state != PAD_STATE_FINDCTP1)
        return; /* busy with a request: what was held stays held */
    p->pad.connected = 1;
    if (set_up(port)) return;
    read_buttons(port);
    drive_motor(port, dt);
}

void fk_pad_update(float dt)
{
    for (int port = 0; port < FK_PADS; port++)
        update_port(port, dt);
}

const FkPad *fk_pad(int port)
{
    return &ports[port].pad;
}

void fk_pad_rumble(int port, float strength, float seconds)
{
    ports[port].rumble_strength = strength > 1 ? 1 : strength;
    ports[port].rumble_time     = seconds;
}
