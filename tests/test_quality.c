/* The governor lowers the detail before frames are lost, comes back after a calm, and does not swing. */
#include "../src/quality.c"

#include <assert.h>
#include <stdio.h>

static void run(int frames, float load)
{
    for (int i = 0; i < frames; i++)
        quality_step(load);
}

int main(void)
{
    run(600, .6f);
    assert(fk_quality_level() == 0 && fk_quality_smoothness() == 100);

    quality_step(20); /* a load screen is not a slow frame */
    assert(fk_quality_smoothness() == 100);

    run(STRAIN_LIMIT, .95f); /* close to the limit, nothing lost yet */
    assert(fk_quality_level() == 1 && fk_quality_smoothness() == 100);

    run(FIRST_WAIT, .6f);
    assert(fk_quality_level() == 1);
    run(5, .6f);
    assert(fk_quality_level() == 0);

    run(100, 1.5f);
    assert(fk_quality_level() == MAX_LEVEL && fk_quality_smoothness() < 100 && fk_quality_worst() > 1);

    /* A scene that only fits with less detail: going back up must get rarer and rarer. */
    int changes = 0, previous = fk_quality_level();
    for (int i = 0; i < 60 * 300; i++) {
        quality_step(fk_quality_level() >= 2 ? .6f : .97f);
        changes += fk_quality_level() != previous;
        previous = fk_quality_level();
    }
    printf("quality: %d changes in five minutes\n", changes);
    assert(changes < 30);
    return 0;
}
