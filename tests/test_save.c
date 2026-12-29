/* Saves on a fake card that dies after every possible number of operations. Whatever the moment, the next boot must
   find one of the two games, whole. */
#include "../src/save.c"

#include <assert.h>
#include <stdlib.h>

enum { CARD_FILES = 8, NEVER = 1 << 30 };

typedef struct {
    char name[64];
    int exists, size;
    u8 bytes[sizeof(Block)];
} CardFile;

static struct {
    CardFile files[CARD_FILES];
    int has_folder, formatted, inserted, free_kb;
    int open_file, position;
    int operations_left; /* until the power goes */
    int result;
} card;

typedef struct {
    int level;
    char text[300];
} Game;

static const u8 icon[2048], icon_sys[ICON_SYS_SIZE];

/* ---- the fake card ---- */

static int answer(int result)
{
    card.result = card.inserted ? result : -10;
    return 0;
}

static int has_power(void)
{
    return card.operations_left > 0 && card.operations_left--;
}

static CardFile *find_file(const char *path)
{
    for (int i = 0; i < CARD_FILES; i++) {
        if (card.files[i].exists && !strcmp(card.files[i].name, path)) return &card.files[i];
    }
    return NULL;
}

int mcInit(int type)
{
    (void)type;
    return 0;
}

int mcGetInfo(int port, int slot, int *type, int *free_kb, int *format)
{
    (void)port, (void)slot;
    *type    = CARD_PS2;
    *free_kb = card.free_kb;
    *format  = card.formatted;
    return answer(card.formatted ? 0 : NOT_FORMATTED);
}

int mcGetDir(int port, int slot, const char *pattern, unsigned mode, int count, sceMcTblGetDir *entries)
{
    (void)port, (void)slot, (void)pattern, (void)mode, (void)count;
    if (!card.has_folder) return answer(NOT_FOUND);
    int found = 1; /* the folder itself */
    memset(entries, 0, sizeof *entries);
    strcpy((char *)entries[0].EntryName, ".");
    for (int i = 0; i < CARD_FILES; i++) {
        if (!card.files[i].exists) continue;
        strcpy((char *)entries[found].EntryName, strrchr(card.files[i].name, '/') + 1);
        entries[found++].FileSizeByte = card.files[i].size;
    }
    return answer(found);
}

int mcMkDir(int port, int slot, const char *path)
{
    (void)port, (void)slot, (void)path;
    if (has_power()) card.has_folder = 1;
    return answer(0);
}

int mcOpen(int port, int slot, const char *path, int mode)
{
    (void)port, (void)slot;
    CardFile *found = find_file(path);
    if (!found && !(mode & OPEN_CREATE)) return answer(NOT_FOUND);
    if (!found) {
        for (found = card.files; found->exists; found++)
            ;
        if (has_power()) {
            found->exists = 1;
            strcpy(found->name, path);
        }
    }
    card.open_file = found - card.files;
    return answer(card.open_file);
}

int mcRead(int file_handle, void *buffer, int size)
{
    CardFile *source = &card.files[file_handle];
    if (size > source->size) size = source->size;
    memcpy(buffer, source->bytes, size);
    return answer(size);
}

int mcWrite(int file_handle, const void *buffer, int size)
{
    CardFile *written = &card.files[file_handle];
    for (int done = 0; done < size; done += 64) { /* the power can go in the middle */
        if (!has_power()) break;
        int piece = size - done < 64 ? size - done : 64;
        memcpy(written->bytes + done, (const u8 *)buffer + done, piece);
        if (written->size < done + piece) written->size = done + piece;
    }
    return answer(size);
}

int mcClose(int file_handle)
{
    (void)file_handle;
    return answer(0);
}

int mcSync(int mode, int *command, int *result)
{
    (void)mode, (void)command;
    *result = card.result;
    return 1;
}

/* ---- the game ---- */

static int is_valid(const void *data)
{
    return ((const Game *)data)->level < 1000;
}

static int refuse_lower_level(void *outgoing_data, const void *saved)
{
    return ((Game *)outgoing_data)->level >= ((const Game *)saved)->level;
}

static FkSaveConfig game_config = {
    .folder    = "/TEST",
    .copies    = {"a.bin", "b.bin"},
    .icon_name = "icon.icn",
    .icon_sys  = icon_sys,
    .icon      = icon,
    .icon_size = sizeof icon,
    .magic     = 0x54534554,
    .version   = 2,
    .size      = sizeof(Game),
    .valid     = is_valid,
};

static FkSaveState run(void)
{
    for (int i = 0; i < 1000 && fk_save_is_busy(); i++)
        fk_save_update(1 / 60.f);
    assert(!fk_save_is_busy());
    return fk_save_update(0);
}

static void boot(void)
{
    step = STEP_NONE;
    memset(on_card, 0, sizeof on_card);
    card.operations_left = NEVER;
    assert(fk_save_init(&game_config));
}

static FkSaveState store(int level)
{
    Game game = {.level = level};
    memset(game.text, level, sizeof game.text);
    assert(fk_save_store(&game));
    return run();
}

static int load_level(void)
{
    boot();
    assert(fk_save_load());
    if (run() != FK_SAVE_LOADED) return -1;
    const Game *game = fk_save_data();
    for (unsigned i = 0; i < sizeof game->text; i++)
        assert(game->text[i] == (char)game->level);
    return game->level;
}

static void insert_card(void)
{
    memset(&card, 0, sizeof card);
    card.inserted = card.formatted = 1;
    card.free_kb                   = 8000;
}

static int test_power_cuts(void)
{
    int cuts = 0;
    for (int saves_before = 0; saves_before < 4; saves_before++) {
        for (int cut = 0;; cut++, cuts++) {
            insert_card();
            boot();
            for (int level = 1; level <= saves_before; level++)
                assert(store(level) == FK_SAVE_STORED);
            card.operations_left = cut;
            store(100);
            int finished = card.operations_left > 0;
            int level    = load_level();
            assert(level == 100 || (!finished && level == (saves_before ? saves_before : -1)));
            assert(store(101) == FK_SAVE_STORED && load_level() == 101);
            if (finished) break;
        }
    }
    return cuts;
}

static void test_bad_cards(void)
{
    insert_card();
    boot();
    assert(fk_save_load() && run() == FK_SAVE_EMPTY);
    card.free_kb = 3;
    assert(store(1) == FK_SAVE_FULL && !card.has_folder);
    card.formatted = 0;
    assert(store(1) == FK_SAVE_UNFORMATTED && !card.has_folder);
    card.inserted = 0;
    assert(store(1) == FK_SAVE_NO_CARD);
}

static void test_damage(void)
{
    insert_card();
    boot();
    store(1);
    store(2);
    find_file("/TEST/b.bin")->bytes[40] ^= 1;
    assert(load_level() == 1);
    find_file("/TEST/a.bin")->bytes[40] ^= 1;
    assert(load_level() == -1 && fk_save_update(0) == FK_SAVE_DAMAGED);
}

static void test_hooks(void)
{
    insert_card();
    boot();
    game_config.merge = refuse_lower_level;
    assert(store(5) == FK_SAVE_STORED && store(4) == FK_SAVE_REFUSED && load_level() == 5);
    game_config.merge = NULL;
    assert(store(2000) == FK_SAVE_STORED && load_level() == 5); /* not valid: the other copy is used */
}

int main(void)
{
    int cuts = test_power_cuts();
    test_bad_cards();
    test_damage();
    test_hooks();
    printf("save: %d power cuts survived\n", cuts);
    return 0;
}
