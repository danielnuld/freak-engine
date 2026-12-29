/* Host stand-in for libmc: the calls save.c uses, implemented by the fake card of test_save.c. */
#pragma once
enum { MC_TYPE_XMC = 1 };
typedef struct {
    unsigned FileSizeByte;
    unsigned char EntryName[32];
} sceMcTblGetDir;
int mcInit(int type);
int mcGetInfo(int port, int slot, int *type, int *free_kb, int *format);
int mcGetDir(int port, int slot, const char *pattern, unsigned mode, int count, sceMcTblGetDir *entries);
int mcMkDir(int port, int slot, const char *path);
int mcOpen(int port, int slot, const char *path, int mode);
int mcRead(int handle, void *buffer, int size);
int mcWrite(int handle, const void *buffer, int size);
int mcClose(int handle);
int mcSync(int mode, int *command, int *result);
