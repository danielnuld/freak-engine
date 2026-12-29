/* quality.h: fed by video.c at the end of every frame. */
#ifndef FREAK_QUALITY_H
#define FREAK_QUALITY_H

/* frame_load: time until the last of EE, VU1 and GS finished, over the time a frame has. */
void quality_step(float frame_load);

#endif
