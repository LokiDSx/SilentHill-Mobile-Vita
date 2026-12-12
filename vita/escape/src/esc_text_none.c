/* No translation table: the game shows its own text. A personal build can add an esc_text.c
 * with English lines (keyed by fingerprint, see esc_host.c); it is not part of this repository. */
#include <stdint.h>
const struct { uint32_t h; int n; const char *en; } esc_text[] = { { 0, -1, "" } };
const int esc_text_n = 0;
