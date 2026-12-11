#ifndef ESC_HOST_H
#define ESC_HOST_H
#include <stdint.h>
/* same button bits and layout as the Orphan engine's Pad */
enum { ESC_B_UP = 1, ESC_B_DOWN = 2, ESC_B_LEFT = 4, ESC_B_RIGHT = 8, ESC_B_CROSS = 16, ESC_B_CIRCLE = 32, ESC_B_TRI = 64,
       ESC_B_SQUARE = 128, ESC_B_START = 256, ESC_B_SELECT = 512, ESC_B_L = 1024, ESC_B_R = 2048 };
typedef struct { uint32_t pressed, held; int lx, ly; } EscPad;
int  esc_init(const char *dir);                         /* folder with game.jar + esc_font.bin; 0 = ok */
void esc_frame(uint32_t *fb, int stride, const EscPad *pad, uint32_t ms);   /* 480x272 ABGR */
int  esc_finished(void);
/* the same frame in parts, for hosts that scale the phone screen themselves (PSP graphics chip) */
void esc_step(const EscPad *pad, uint32_t ms);           /* input, game, music */
const uint32_t *esc_screen(void);                       /* phone screen 240x320 ABGR */
int  esc_vertical(void);                                /* 1: sideways view (362x272 rotated), 0: 204x272 at x=138 */
void esc_panel(uint32_t *fb, int stride);               /* side panel over the whole 480x272 screen */
void esc_overlay(uint32_t *fb, int stride);             /* end / error message, if any */
void esc_sound_reset(void);
void esc_shutdown(void);
#endif
