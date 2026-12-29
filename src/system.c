#include "freak/system.h"
#include "gfx_internal.h"

#include <iopcontrol.h>
#include <sifrpc.h>
#include <string.h>

#define EE_CLOCK 294912000.f

static int from_disc;

void fk_system_init(int argc, char **argv)
{
    from_disc = argc > 0 && !strncmp(argv[0], "cdrom", 5);
    SifInitRpc(0);
    if (from_disc) return;
    while (!SifIopReset("", 0))
        ;
    while (!SifIopSync())
        ;
    SifInitRpc(0);
}

int fk_system_from_disc(void)
{
    return from_disc;
}

float fk_system_frame_time(float limit)
{
    static u32 previous;
    u32 now       = clock_cycles();
    float seconds = previous ? (now - previous) / EE_CLOCK : 0;
    previous      = now;
    return seconds < limit ? seconds : limit;
}
