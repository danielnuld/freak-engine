/* quality.c: the governor. It lowers the detail when frames get close to the limit, before any is lost, and raises it
   again only after a long calm. If raising it fails soon, the next attempt waits twice as long. */
#include "quality.h"

#include "freak/gfx.h"

enum { MAX_LEVEL = 3, FIRST_WAIT = 180, LONGEST_WAIT = 3600, RELAPSE = 120, STRAIN_LIMIT = 4 };

/* Fractions of a frame. Above LOADING it was a load, not a frame. */
#define HEAVY   .93f
#define LIGHT   .74f
#define LOADING 6.f

static struct {
    int level;
    int frames, late;
    int strain, calm;
    int since_change, wait;
    float worst;
} governor = {.wait = FIRST_WAIT, .since_change = 999};

static void change_level(int step)
{
    governor.level += step;
    governor.strain       = 0;
    governor.calm         = 0;
    governor.since_change = 0;
}

void quality_step(float frame_load)
{
    if (frame_load > LOADING) return;
    int is_late = frame_load > 1;
    governor.frames++;
    governor.late += is_late;
    if (frame_load > governor.worst) governor.worst = frame_load;
    governor.since_change++;
    if (frame_load > HEAVY)
        governor.strain += 1 + is_late;
    else if (governor.strain > 0)
        governor.strain--;
    governor.calm = frame_load < LIGHT ? governor.calm + 1 : 0;

    if (governor.strain >= STRAIN_LIMIT && governor.level < MAX_LEVEL) {
        if (governor.since_change < RELAPSE && governor.wait < LONGEST_WAIT) governor.wait *= 2;
        change_level(+1);
    } else if (governor.calm > governor.wait && governor.level > 0) {
        change_level(-1);
    }
}

int fk_quality_level(void)
{
    return governor.level;
}

int fk_quality_smoothness(void)
{
    if (!governor.frames) return 100;
    return 100 - (governor.late * 100 + governor.frames - 1) / governor.frames;
}

float fk_quality_worst(void)
{
    return governor.worst;
}

void fk_quality_reset(void)
{
    governor.worst  = 0;
    governor.frames = governor.late = 0;
    governor.wait                   = FIRST_WAIT;
}
