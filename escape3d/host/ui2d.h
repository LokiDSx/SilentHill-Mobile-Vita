#ifndef SH_UI2D_H
#define SH_UI2D_H
#include "gles.h"
typedef struct { Tex t; int w, h; float u1, v1; } UiImg;
UiImg *ui_img(const char *drawable);
UiImg *ui_text(const char *s, float size, uint32_t rgb);
void ui_free(UiImg *im);
void ui_draw(UiImg *im, float x, float y, float w, float h, float alpha);
void ui_draw_tint(UiImg *im, float x, float y, float w, float h, float r, float g, float b, float a);
void ui_fill(float x, float y, float w, float h, float r, float g, float b, float a);
#endif
