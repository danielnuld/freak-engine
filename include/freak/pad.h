/* pad.h: the two controllers. */
#ifndef FREAK_PAD_H
#define FREAK_PAD_H

#include <tamtypes.h>

enum { FK_PADS = 2 };

/* Bits of held, pressed and released. */
enum {
    FK_SELECT   = 0x0001,
    FK_L3       = 0x0002,
    FK_R3       = 0x0004,
    FK_START    = 0x0008,
    FK_UP       = 0x0010,
    FK_RIGHT    = 0x0020,
    FK_DOWN     = 0x0040,
    FK_LEFT     = 0x0080,
    FK_L2       = 0x0100,
    FK_R2       = 0x0200,
    FK_L1       = 0x0400,
    FK_R1       = 0x0800,
    FK_TRIANGLE = 0x1000,
    FK_CIRCLE   = 0x2000,
    FK_CROSS    = 0x4000,
    FK_SQUARE   = 0x8000,
};

typedef struct {
    int connected, analog;
    u16 held, pressed, released;
    float left_x, left_y; /* -1..1, right and up positive, dead zone removed */
    float right_x, right_y;
} FkPad;

/* Loads the console's own modules. Call it before fk_audio_init and fk_save_init, which share the SIO2 bus. */
int fk_pad_init(void);

/* Once per frame, before reading. */
void fk_pad_update(float dt);
const FkPad *fk_pad(int port);

/* strength 0..1 for that many seconds. */
void fk_pad_rumble(int port, float strength, float seconds);

#endif
