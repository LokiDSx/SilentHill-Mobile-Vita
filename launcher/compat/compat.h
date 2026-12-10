/* Force-included when the unchanged engine sources are compiled into the launcher.
 * Supplies POSIX functions that some Windows C runtimes lack, without editing the engine. */
#ifndef ORPHAN_COMPAT_H
#define ORPHAN_COMPAT_H
#include <string.h>
#if defined(_WIN32)
char *orphan_strsep(char **stringp, const char *delim);
#define strsep orphan_strsep
#if defined(_MSC_VER)
#define strdup _strdup
#endif
#endif
#endif
