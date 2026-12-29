/* save.h: one saved game on the memory card in slot 1, kept as two alternating copies with a serial number and a CRC.
   Writing always replaces the older copy, so pulling the card out or losing power leaves the other one alive.

   Nothing waits: ask with fk_save_load or fk_save_store, then call fk_save_update every frame and watch the state.
   It never formats a card nor touches anything outside its folder. */
#ifndef FREAK_SAVE_H
#define FREAK_SAVE_H

enum { FK_SAVE_MAX = 8 * 1024 };

typedef enum {
    FK_SAVE_IDLE,
    FK_SAVE_EMPTY, /* good card without a save of this game */
    FK_SAVE_LOADING,
    FK_SAVE_STORING,
    FK_SAVE_LOADED,
    FK_SAVE_STORED,
    FK_SAVE_NO_CARD,
    FK_SAVE_UNFORMATTED,
    FK_SAVE_FULL,
    FK_SAVE_DAMAGED, /* there are files, but no copy is good */
    FK_SAVE_ERROR,   /* the card was pulled out or does not answer */
    FK_SAVE_REFUSED, /* merge said no: nothing was written */
} FkSaveState;

typedef struct {
    const char *folder;    /* "/MYGAME" */
    const char *copies[2]; /* file names of the two copies */
    const char *icon_name; /* the name icon_sys refers to */
    const void *icon_sys;  /* the 964 bytes the browser reads */
    const void *icon;
    int icon_size;
    unsigned magic, version;
    int size; /* bytes of the game's data, up to FK_SAVE_MAX */

    /* All optional. valid: checks what was read even though its CRC is right; anything later used as an index must be
       checked here. upgrade: turns data of an older version into the current one, returns 0 if it cannot. merge: runs
       before writing over a good save and may bring things from it into the outgoing data; returns 0 to refuse. */
    int (*valid)(const void *data);
    int (*upgrade)(void *data, unsigned version, int size);
    int (*merge)(void *outgoing, const void *on_card);
} FkSaveConfig;

/* After fk_pad_init. Returns 0 when there is no way to save. config must stay in memory. */
int fk_save_init(const FkSaveConfig *config);

/* Both return 0 when busy: ask again on another frame. fk_save_store copies the data. */
int fk_save_load(void);
int fk_save_store(const void *data);

FkSaveState fk_save_update(float dt);
int fk_save_is_busy(void);
float fk_save_state_time(void); /* seconds in the current state, to let a message fade */

/* What the card holds after LOADED or STORED. */
const void *fk_save_data(void);

#endif
