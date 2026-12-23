#ifndef SH_UI_H
#define SH_UI_H
#include <stdint.h>
/* PSP button bits (same values as pspctrl.h) */
enum { P_SELECT = 0x1, P_START = 0x8, P_UP = 0x10, P_RIGHT = 0x20, P_DOWN = 0x40, P_LEFT = 0x80, P_L = 0x100, P_R = 0x200,
       P_TRI = 0x1000, P_CIRCLE = 0x2000, P_CROSS = 0x4000, P_SQUARE = 0x8000 };
typedef struct { uint32_t pressed, held; int lx, ly; int motion; float mx, my, mz; } UiPad;
void ui_init(void);
void ui_frame(const UiPad *p);        /* one 50 ms tick: input, game or menu, drawing */
void ui_fatal(const char *msg);
extern int ui_state;
extern int ui_motion_calib;            /* 1: take the current hold as the level position */
#endif
