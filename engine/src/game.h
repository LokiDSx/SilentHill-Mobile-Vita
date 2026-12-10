#ifndef GAME_H
#define GAME_H
#include <stdint.h>
#define SCR_W 480
#define SCR_H 272
enum { B_UP = 1, B_DOWN = 2, B_LEFT = 4, B_RIGHT = 8, B_CROSS = 16, B_CIRCLE = 32, B_TRI = 64,
       B_SQUARE = 128, B_START = 256, B_SELECT = 512, B_L = 1024, B_R = 2048 };
typedef struct { uint32_t pressed, held; int lx, ly; } Pad;   /* lx/ly: analog -128..127 */
int  ui_init(const char *dir);                                /* 0 = ok */
void ui_frame(uint32_t *fb, int stride, const Pad *pad, uint32_t ms);   /* ABGR8888 framebuffer */
#endif
