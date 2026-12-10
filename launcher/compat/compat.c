#include <string.h>
#if defined(_WIN32)
char *orphan_strsep(char **stringp, const char *delim) {
    char *s = *stringp, *p;
    if (!s) return NULL;
    p = s + strcspn(s, delim);
    if (*p) { *p = '\0'; *stringp = p + 1; } else *stringp = NULL;
    return s;
}
#endif
