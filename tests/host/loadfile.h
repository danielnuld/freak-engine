/* Host stand-in: every module loads. */
#pragma once
static inline int SifLoadModule(const char *path, int size, const char *arguments)
{
    return (void)path, (void)size, (void)arguments, 1;
}
