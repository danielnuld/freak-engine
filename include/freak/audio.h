/* audio.h: sound effects and looping music, all of it resident in the SPU2's 2 MB. If the modules do not load, every
   call does nothing and the game goes on without sound. */
#ifndef FREAK_AUDIO_H
#define FREAK_AUDIO_H

/* Loops use the first voices, one each; effects share the rest. */
enum { FK_VOICES = 24, FK_LOOPS = 9 };

/* bank: made by tools/soundbank.py and 64-byte aligned. Returns 1 when there is sound. */
int fk_audio_init(const void *bank);

/* Once per frame: moves the volume of the loops. */
void fk_audio_update(float dt);

/* volume 0..1, pan -1 left..1 right. Without a free voice, or too soon after the same sound, it is not played. */
void fk_audio_play(int sound, float volume, float pan);
void fk_audio_stop_effects(void);

/* Gives a loop voice its sound. It starts the first time its volume rises above 0. */
void fk_audio_loop_set(int loop, int sound, float pan);

/* Heads for volume at speed units per second. */
void fk_audio_loop_volume(int loop, float volume, float speed);

#endif
