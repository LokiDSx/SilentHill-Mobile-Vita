#ifndef MIDP_LIB_H
#define MIDP_LIB_H
#include <stdint.h>
#include "jvm.h"

#define MIDP_W 240
#define MIDP_H 320
#define MIDP_FONT_ROWS 16       /* glyph cell rows in the font file */
#define MIDP_FONT_H 13          /* Font.getHeight() */
#define MIDP_FONT_ASCENT 10

typedef struct Image { int w, h; uint32_t *px; uint32_t *runs; uint32_t *rowoff; } Image;   /* ABGR8888; runs: built on first draw */

extern uint32_t midp_fb[MIDP_W * MIDP_H];
extern int midp_repaint_pending, midp_exit;
extern Obj *midp_current;
extern char midp_dir[512];
extern Image *(*midp_image_hook)(const char *name, Image *orig);   /* replace pictures (translation) */

void   midp_reset(void);
int    midp_load_font(const char *path);
int    midp_char_width(uint16_t c, int bold);
void   midp_draw_glyph(int x, int y, uint16_t c, uint32_t col, int bold);
Image *midp_decode_png(const uint8_t *b, int len);
Obj   *midp_graphics(void);
int    midp_text(uint32_t *buf, int stride, int bw, int bh, int x, int y, const char *utf8, uint32_t col, int bold);
int    midp_text_width(const char *utf8);
#endif
