/* save.c: a state machine over libmc, one step per answer of the card. Storing reads the card first (to find the older
   copy and to merge), writes, and reads back to be sure. */
#include "freak/save.h"

#include <libmc.h>
#include <loadfile.h>
#include <stdio.h>
#include <string.h>
#include <tamtypes.h>

enum { FILE_ICON, FILE_ICON_SYS, FILE_COPY_0, FILE_COPY_1, FILES };
enum { ICON_SYS_SIZE = 964, DIRECTORY_ENTRIES = 16, CARD_PS2 = 2 };
enum { OPEN_READ = 1, OPEN_WRITE = 2, OPEN_CREATE = 0x200 };
enum { NOT_FORMATTED = -2, NO_SPACE = -3, NOT_FOUND = -4 }; /* libmc results */
enum { NO_FILE = -1, NO_FOLDER = -2 };                      /* values of file_size */
#define ANSWER_LIMIT 8.f

typedef enum { JOB_LOAD, JOB_STORE, JOB_VERIFY } Job;

typedef enum {
    STEP_NONE,
    STEP_CARD_INFO,
    STEP_LIST,
    STEP_OPEN_READ,
    STEP_READ,
    STEP_CLOSE_READ,
    STEP_MAKE_FOLDER,
    STEP_OPEN_WRITE,
    STEP_WRITE,
    STEP_CLOSE_WRITE,
} Step;

/* On the card the CRC follows the data directly, and the file is padded to 64 bytes. */
typedef struct {
    u32 magic, version, size, serial;
} Header;

enum { BLOCK_SIZE = sizeof(Header) + FK_SAVE_MAX + 64 };

typedef union {
    Header header;
    u8 bytes[BLOCK_SIZE];
} __attribute__((aligned(64))) Block;

static const FkSaveConfig *config;
static Block copies[2], outgoing;
static u8 on_card[FK_SAVE_MAX];
static sceMcTblGetDir directory[DIRECTORY_ENTRIES] __attribute__((aligned(64)));

static FkSaveState state;
static Step step;
static Job job;
static float waiting, state_time;
static int available;
static int was_formatted = 1;
static int card_type, free_kb, card_format;
static int file, handle;
static int file_size[FILES];
static unsigned pending; /* one bit per file still to read or write */
static int failure;      /* first libmc error of this job */
static int target;       /* copy being replaced */

/* ---- blocks ---- */

static u32 crc32(const u8 *bytes, int count)
{
    u32 crc = ~0u;
    while (count--) {
        crc ^= *bytes++;
        for (int bit = 0; bit < 8; bit++)
            crc = crc >> 1 ^ (0xedb88320u & -(crc & 1));
    }
    return ~crc;
}

static u8 *block_data(Block *block)
{
    return block->bytes + sizeof(Header);
}

static int file_bytes(int data_size)
{
    return (sizeof(Header) + data_size + sizeof(u32) + 63) & ~63;
}

static void seal(Block *block)
{
    u32 crc = crc32(block->bytes, sizeof(Header) + block->header.size);
    memcpy(block_data(block) + block->header.size, &crc, sizeof crc);
}

static int crc_matches(Block *block)
{
    u32 stored;
    if (block->header.magic != config->magic || block->header.size > FK_SAVE_MAX) return 0;
    memcpy(&stored, block_data(block) + block->header.size, sizeof stored);
    return stored == crc32(block->bytes, sizeof(Header) + block->header.size);
}

static void upgrade_block(Block *block)
{
    if (block->header.version == config->version || !config->upgrade) return;
    if (!config->upgrade(block_data(block), block->header.version, block->header.size)) return;
    block->header.version = config->version;
    block->header.size    = config->size;
}

static int is_good(Block *block)
{
    if (!crc_matches(block)) return 0;
    upgrade_block(block);
    if (block->header.version != config->version || (int)block->header.size != config->size) return 0;
    return !config->valid || config->valid(block_data(block));
}

/* The good copy with the higher serial, or -1. */
static int newest_copy(void)
{
    int good[2] = {is_good(&copies[0]), is_good(&copies[1])};
    if (good[0] && good[1]) return (int)(copies[1].header.serial - copies[0].header.serial) > 0;
    if (good[0]) return 0;
    return good[1] ? 1 : -1;
}

/* ---- steps ---- */

static void enter(FkSaveState next)
{
    state      = next;
    state_time = 0;
}

static void finish(FkSaveState result)
{
    step = STEP_NONE;
    enter(result);
}

static FkSaveState state_for(int result)
{
    if (result == NOT_FORMATTED) return FK_SAVE_UNFORMATTED;
    return result == NO_SPACE ? FK_SAVE_FULL : FK_SAVE_ERROR;
}

/* request: what the libmc call returned, 0 when it was accepted. */
static void wait_for(Step next, int request)
{
    waiting = 0;
    if (request)
        finish(FK_SAVE_ERROR);
    else
        step = next;
}

static const char *file_name(int index)
{
    if (index == FILE_ICON) return config->icon_name;
    return index == FILE_ICON_SYS ? "icon.sys" : config->copies[index - FILE_COPY_0];
}

static const void *file_content(int index, int *size)
{
    if (index == FILE_ICON) {
        *size = config->icon_size;
        return config->icon;
    }
    if (index == FILE_ICON_SYS) {
        *size = ICON_SYS_SIZE;
        return config->icon_sys;
    }
    *size = file_bytes(config->size);
    return &outgoing;
}

static void open_file(int flags)
{
    char path[64];
    snprintf(path, sizeof path, "%s/%s", config->folder, file_name(file));
    wait_for(flags == OPEN_READ ? STEP_OPEN_READ : STEP_OPEN_WRITE, mcOpen(0, 0, path, flags));
}

static void write_next(void)
{
    for (file = 0; file < FILES; file++) {
        if (pending >> file & 1) {
            open_file(OPEN_WRITE | (file_size[file] < 0 ? OPEN_CREATE : 0));
            return;
        }
    }
}

/* Marks the older copy and whatever is missing. Returns the kilobytes that takes. The first time both copies are
   created, so that later saves never need more room. */
static int plan_writing(int newest)
{
    enum { FOLDER_KB = 4 };
    int has_folder = file_size[0] > NO_FOLDER;
    int needed     = has_folder ? 0 : FOLDER_KB;
    target         = newest < 0 ? 0 : !newest;
    pending        = 1u << (FILE_COPY_0 + target);
    for (int i = 0; i < FILES; i++) {
        int size;
        file_content(i, &size);
        if (file_size[i] >= size) continue;
        pending |= 1u << i;
        needed += (size + 1023) / 1024;
    }
    return needed;
}

static void start_writing(int newest)
{
    if (newest >= 0 && config->merge && !config->merge(block_data(&outgoing), block_data(&copies[newest]))) {
        finish(FK_SAVE_REFUSED);
        return;
    }
    if (plan_writing(newest) > free_kb) {
        finish(FK_SAVE_FULL);
        return;
    }
    outgoing.header = (Header){.magic   = config->magic,
                               .version = config->version,
                               .size    = config->size,
                               .serial  = newest < 0 ? 1 : copies[newest].header.serial + 1};
    seal(&outgoing);
    failure = 0;
    if (file_size[0] > NO_FOLDER)
        write_next();
    else
        wait_for(STEP_MAKE_FOLDER, mcMkDir(0, 0, config->folder));
}

static void finish_verifying(void)
{
    if (memcmp(&copies[target], &outgoing, file_bytes(config->size))) {
        finish(FK_SAVE_ERROR);
        return;
    }
    memcpy(on_card, block_data(&outgoing), config->size);
    finish(FK_SAVE_STORED);
}

static void finish_loading(int newest)
{
    if (newest < 0) {
        int has_files = file_size[FILE_COPY_0] >= 0 || file_size[FILE_COPY_1] >= 0;
        finish(has_files ? FK_SAVE_DAMAGED : FK_SAVE_EMPTY);
        return;
    }
    memcpy(on_card, block_data(&copies[newest]), config->size);
    finish(FK_SAVE_LOADED);
}

static void copies_read(void)
{
    if (job == JOB_VERIFY) {
        finish_verifying();
        return;
    }
    int newest = newest_copy();
    if (newest < 0 && failure)
        finish(state_for(failure)); /* could not be read: do not write over it either */
    else if (job == JOB_LOAD)
        finish_loading(newest);
    else
        start_writing(newest);
}

static void read_next(void)
{
    for (file = FILE_COPY_0; file < FILES; file++) {
        if (pending >> file & 1) {
            open_file(OPEN_READ);
            return;
        }
    }
    copies_read();
}

static void card_answered(int result)
{
    if (result == -1) was_formatted = 1; /* another card */
    if (result == NOT_FORMATTED) was_formatted = 0;
    if (result < NOT_FORMATTED || result > 0 || card_type != CARD_PS2) {
        was_formatted = 1;
        finish(FK_SAVE_NO_CARD);
        return;
    }
    if (!was_formatted) {
        finish(FK_SAVE_UNFORMATTED);
        return;
    }
    char pattern[64];
    snprintf(pattern, sizeof pattern, "%s/*", config->folder);
    wait_for(STEP_LIST, mcGetDir(0, 0, pattern, 0, DIRECTORY_ENTRIES, directory));
}

static void folder_listed(int entries)
{
    if (entries < 0 && entries != NOT_FOUND) {
        finish(state_for(entries));
        return;
    }
    for (int i = 0; i < FILES; i++) {
        file_size[i] = entries > 0 ? NO_FILE : NO_FOLDER;
        for (int k = 0; k < entries; k++) {
            if (!strncmp((char *)directory[k].EntryName, file_name(i), 32)) file_size[i] = directory[k].FileSizeByte;
        }
    }
    memset(copies, 0, sizeof copies);
    pending = 0;
    for (int i = FILE_COPY_0; i < FILES; i++)
        pending |= (file_size[i] > (int)sizeof(Header)) << i;
    read_next();
}

static void start_verifying(void)
{
    job = JOB_VERIFY;
    memset(copies, 0, sizeof copies);
    pending = 1u << (FILE_COPY_0 + target);
    read_next();
}

static void file_written(int result)
{
    if (result < 0 && !failure) failure = result;
    if (failure) {
        finish(state_for(failure));
        return;
    }
    pending &= ~(1u << file);
    if (pending)
        write_next();
    else
        start_verifying();
}

static void advance(int result)
{
    int size;
    switch (step) {
    case STEP_CARD_INFO:
        card_answered(result);
        break;
    case STEP_LIST:
        folder_listed(result);
        break;
    case STEP_OPEN_READ:
        pending &= ~(1u << file);
        if (result < 0) {
            failure = result;
            read_next();
            break;
        }
        handle = result;
        wait_for(STEP_READ, mcRead(handle, &copies[file - FILE_COPY_0], sizeof(Block)));
        break;
    case STEP_READ:
        if (result < 0) {
            failure = result;
            memset(&copies[file - FILE_COPY_0], 0, sizeof(Block));
        }
        wait_for(STEP_CLOSE_READ, mcClose(handle));
        break;
    case STEP_CLOSE_READ:
        read_next();
        break;
    case STEP_MAKE_FOLDER:
        if (result < 0)
            finish(state_for(result));
        else
            write_next();
        break;
    case STEP_OPEN_WRITE:
        if (result < 0) {
            finish(state_for(result));
            break;
        }
        handle              = result;
        const void *content = file_content(file, &size);
        wait_for(STEP_WRITE, mcWrite(handle, content, size));
        break;
    case STEP_WRITE:
        file_content(file, &size);
        if (result != size) failure = result < 0 ? result : NO_SPACE;
        wait_for(STEP_CLOSE_WRITE, mcClose(handle));
        break;
    case STEP_CLOSE_WRITE:
        file_written(result);
        break;
    case STEP_NONE:
        break;
    }
}

/* ---- what the game calls ---- */

int fk_save_init(const FkSaveConfig *save_config)
{
    config    = save_config;
    available = 0;
    if (config->size > FK_SAVE_MAX) return 0;
    /* Without MCSERV mcInit never comes back. */
    if (SifLoadModule("rom0:XMCMAN", 0, NULL) < 0 || SifLoadModule("rom0:XMCSERV", 0, NULL) < 0) return 0;
    available = mcInit(MC_TYPE_XMC) >= 0;
    return available;
}

static int start_job(Job next)
{
    if (!available) {
        enter(FK_SAVE_ERROR);
        return 1;
    }
    job     = next;
    failure = 0;
    enter(next == JOB_LOAD ? FK_SAVE_LOADING : FK_SAVE_STORING);
    wait_for(STEP_CARD_INFO, mcGetInfo(0, 0, &card_type, &free_kb, &card_format));
    return 1;
}

int fk_save_load(void)
{
    return step == STEP_NONE && start_job(JOB_LOAD);
}

int fk_save_store(const void *data)
{
    if (step != STEP_NONE) return 0;
    memset(&outgoing, 0, sizeof outgoing);
    memcpy(block_data(&outgoing), data, config->size);
    return start_job(JOB_STORE);
}

FkSaveState fk_save_update(float dt)
{
    int command, result = 0;
    state_time += dt;
    if (step == STEP_NONE) return state;
    if (!mcSync(1, &command, &result)) {
        waiting += dt; /* no answer yet. After a while the player is told, but a late answer still counts */
        if (waiting > ANSWER_LIMIT && state != FK_SAVE_ERROR) enter(FK_SAVE_ERROR);
        return state;
    }
    advance(result);
    return state;
}

int fk_save_is_busy(void)
{
    return step != STEP_NONE;
}

float fk_save_state_time(void)
{
    return state_time;
}

const void *fk_save_data(void)
{
    return on_card;
}
