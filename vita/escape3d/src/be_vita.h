#ifndef SH_BE_VITA_H
#define SH_BE_VITA_H
#include <stdint.h>

/* Starts the GPU renderer (vitaGL over GXM). Returns 1 when the GPU is ready. */
int be_vita_start(void);
/* 1: the frames are drawn by the GPU, 0: by the software renderer of be_soft.c. */
int be_vita_active(void);
/* Shows the frame the GPU has just drawn. */
void be_vita_present(void);
/* Draws a CPU picture (RGBA, top row first) full screen: only for the error screens. */
void be_vita_showing(const uint32_t *rgba, int w, int h);
#endif
