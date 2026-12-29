/* system.h: start-up. */
#ifndef FREAK_SYSTEM_H
#define FREAK_SYSTEM_H

/* First call of main. Resets the IOP, except when booted from a disc: there it is already clean, and a loader's disc
   driver may live in it. */
void fk_system_init(int argc, char **argv);
int fk_system_from_disc(void);

/* The EE's cycle counter. It goes round every 14.5 seconds. */
enum { FK_CYCLES_PER_SECOND = 294912000 };
unsigned fk_system_cycles(void);

/* Seconds since the previous call, at most limit: a long load must not make the game jump. */
float fk_system_frame_time(float limit);

#endif
