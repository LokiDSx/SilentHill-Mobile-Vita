/* 2D drawing for the menus (the Android views of the original), through the same backend as the game.
 * Coordinates: the PSP screen, 480 x 272, origin top left. */
#include "host.h"
#include "platform.h"
#include "gles.h"
#include "ui2d.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ext/stb_image.h"

int text_width(const char *s, float size);
void text_draw(uint8_t *img, int w, int h, int x, int baseline, const char *s, float size, uint32_t rgb);
static int pow2(int x) { int i = 1; while (i < x) i *= 2; return i; }

static UiImg *make(uint32_t *px, int w, int h, int alpha) {
    UiImg *im = (UiImg *)calloc(1, sizeof *im);
    int pw = pow2(w), ph = pow2(h);
    uint32_t *p = (uint32_t *)calloc((size_t)pw * ph, 4);
    for (int y = 0; y < h; y++) memcpy(p + y * pw, px + y * w, w * 4);
    im->t.used = 1; im->t.w = pw; im->t.h = ph; im->t.has_alpha = alpha; im->t.px = p;
    im->t.min = im->t.mag = 0x2601; im->t.wrap_s = im->t.wrap_t = 0x812F;
    im->w = w; im->h = h; im->u1 = (float)w / pw; im->v1 = (float)h / ph;
    be_tex_upload(&im->t);
    return im;
}

UiImg *ui_img(const char *name) {
    char rel[300]; snprintf(rel, sizeof rel, "res/drawable/%s", name);
    int n; uint8_t *b = plat_read(rel, &n); if (!b) { host_log("missing %s", rel); return NULL; }
    int w, h, c; uint8_t *p = stbi_load_from_memory(b, n, &w, &h, &c, 4); free(b);
    if (!p) return NULL;
    UiImg *im = make((uint32_t *)p, w, h, 1); free(p);
    return im;
}

/* The game draws in 480 x 272, the Vita screen is 960 x 544: a glyph baked at the game size is
 * stretched to twice its size and looks soft. Bake it at k times the size and report the smaller
 * size to the caller, so the picture has one texel per screen pixel. */
#ifndef UI_TEXT_SCALE
#define UI_TEXT_SCALE 1
#endif
UiImg *ui_text(const char *s, float size, uint32_t rgb) {
    const int k = UI_TEXT_SCALE;
    float fs = size * k;
    int w = text_width(s, fs) + 4 * k, h = (int)(fs * 1.35f) + 4 * k;
    if (w < 4) w = 4;
    uint8_t *p = (uint8_t *)calloc((size_t)w * h, 4);
    text_draw(p, w, h, 2 * k, (int)fs + k, s, fs, rgb);
    UiImg *im = make((uint32_t *)p, w, h, 1); free(p);
    im->w = (w + k - 1) / k; im->h = (h + k - 1) / k;   /* same size on screen, more detail */
    return im;
}
void ui_free(UiImg *im) { if (!im) return; be_tex_free(&im->t); free(im->t.px); free(im); }

/* a quad in 320x533 space */
static void quad(Tex *t, float x, float y, float w, float h, float u0, float v0, float u1, float v1, const float *col) {
    GlState save = gs;
    float l = 0, r = 480, b = 272, tp = 0, n = -1, f = 1;
    float m[16] = { 2 / (r - l),0,0,0, 0,2 / (tp - b),0,0, 0,0,-2 / (f - n),0, -(r + l) / (r - l), -(tp + b) / (tp - b), -(f + n) / (f - n), 1 };
    memcpy(gs.proj, m, 64);
    gs.depth_test = 0; gs.fog = 0; gs.lighting = 0; gs.cull = 0; gs.scissor = 0; gs.alpha_test = 0;
    gs.blend = 1; gs.blend_src = 0x302; gs.blend_dst = 0x303; gs.tex_env = 0x2100;
    gs.tex = t;
    Vtx v[6]; float px[4] = { x, x + w, x + w, x }, py[4] = { y, y, y + h, y + h }, pu[4] = { u0, u1, u1, u0 }, pv[4] = { v0, v0, v1, v1 };
    int idx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) { int k = idx[i]; v[i].x = px[k]; v[i].y = py[k]; v[i].z = 0; v[i].u = pu[k]; v[i].v = pv[k]; memcpy(v[i].c, col, 16); }
    be_draw(4, v, 6);
    gs = save;
}

void ui_draw(UiImg *im, float x, float y, float w, float h, float alpha) {
    if (!im) return;
    float c[4] = { 1, 1, 1, alpha };
    quad(&im->t, x, y, w, h, 0, 0, im->u1, im->v1, c);
}
void ui_draw_tint(UiImg *im, float x, float y, float w, float h, float r, float g, float b, float a) {
    if (!im) return;
    float c[4] = { r, g, b, a };
    quad(&im->t, x, y, w, h, 0, 0, im->u1, im->v1, c);
}
void ui_fill(float x, float y, float w, float h, float r, float g, float b, float a) {
    float c[4] = { r, g, b, a };
    quad(NULL, x, y, w, h, 0, 0, 0, 0, c);
}
