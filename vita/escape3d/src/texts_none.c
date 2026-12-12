/* Fallback for host/texts.c: without the text table made from your APK the game
 * shows no in-game text (menus are drawn by ui.c and still work). */
#include <stddef.h>
#include "platform.h"

const char *const *plat_text_lines(const char *key, int *n) {
    (void)key;
    *n = 0;
    return NULL;
}
