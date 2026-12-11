/* PC test backend: a simple software rasterizer (perspective-correct, z-buffer, blending, fog). */
#include "gles.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

int soft_w, soft_h;
uint32_t *soft_fb;            /* RGBA, top row first */
static float *zb;
void tri_assemble(int mode, const Vtx *v, int n);

void be_init(int w, int h) { soft_w = w; soft_h = h; soft_fb = (uint32_t *)calloc(w * h, 4); zb = (float *)malloc(w * h * 4); }
void be_frame_begin(void) {}
void be_game_frame(void) {}
void be_frame_end(void) {}
void be_tex_upload(Tex *t) { (void)t; }
void be_tex_free(Tex *t) { (void)t; }

int be_clear_count;
void be_clear(uint32_t mask) { be_clear_count++;
    if (mask & 0x4000) {
        uint32_t c = (uint32_t)(gs.clear[0] * 255) | (uint32_t)(gs.clear[1] * 255) << 8 | (uint32_t)(gs.clear[2] * 255) << 16 | 0xFF000000u;
        for (int i = 0; i < soft_w * soft_h; i++) soft_fb[i] = c;
    }
    if (mask & 0x100) for (int i = 0; i < soft_w * soft_h; i++) zb[i] = 1.0f;
}
void be_draw(int mode, const Vtx *v, int n) { tri_assemble(mode, v, n); }

static void tex_sample(const Tex *t, float u, float v, float *o) {
    int lin = t->mag == 0x2601;
    float fu = u * t->w - (lin ? 0.5f : 0), fv = v * t->h - (lin ? 0.5f : 0);
    int x0 = (int)floorf(fu), y0 = (int)floorf(fv);
    #define WRAPX(x) (t->wrap_s == 0x2901 ? ((x) % t->w + t->w) % t->w : (x) < 0 ? 0 : (x) >= t->w ? t->w - 1 : (x))
    #define WRAPY(y) (t->wrap_t == 0x2901 ? ((y) % t->h + t->h) % t->h : (y) < 0 ? 0 : (y) >= t->h ? t->h - 1 : (y))
    if (!lin) {
        uint32_t p = t->px[WRAPY(y0) * t->w + WRAPX(x0)];
        for (int k = 0; k < 4; k++) o[k] = ((p >> (8 * k)) & 255) / 255.0f;
        return;
    }
    float ax = fu - x0, ay = fv - y0;
    uint32_t p00 = t->px[WRAPY(y0) * t->w + WRAPX(x0)], p10 = t->px[WRAPY(y0) * t->w + WRAPX(x0 + 1)];
    uint32_t p01 = t->px[WRAPY(y0 + 1) * t->w + WRAPX(x0)], p11 = t->px[WRAPY(y0 + 1) * t->w + WRAPX(x0 + 1)];
    for (int k = 0; k < 4; k++) {
        float a = (p00 >> (8 * k) & 255), b = (p10 >> (8 * k) & 255), c = (p01 >> (8 * k) & 255), d = (p11 >> (8 * k) & 255);
        o[k] = ((a * (1 - ax) + b * ax) * (1 - ay) + (c * (1 - ax) + d * ax) * ay) / 255.0f;
    }
}

static float bf(uint32_t f, const float *s, const float *d, int k) {
    switch (f) {
    case 0: return 0;
    case 1: return 1;
    case 0x300: return s[k];
    case 0x301: return 1 - s[k];
    case 0x302: return s[3];
    case 0x303: return 1 - s[3];
    case 0x304: return d[3];
    case 0x305: return 1 - d[3];
    case 0x306: return d[k];
    case 0x307: return 1 - d[k];
    }
    return 1;
}

typedef struct { float sx, sy, iw, z, u, v, c[4], ez; } SV;

void be_tri(const Vtx *a, const Vtx *b, const Vtx *c) {
    const Vtx *in[3] = { a, b, c }; SV s[3];
    const float *m = gs.proj;
    for (int i = 0; i < 3; i++) {
        const Vtx *v = in[i]; float cl[4];
        for (int r = 0; r < 4; r++) cl[r] = m[r] * v->x + m[4 + r] * v->y + m[8 + r] * v->z + m[12 + r];
        float w = cl[3]; if (w < 1e-5f) w = 1e-5f;
        s[i].iw = 1 / w;
        s[i].sx = (cl[0] * s[i].iw * 0.5f + 0.5f) * soft_w;
        s[i].sy = (0.5f - cl[1] * s[i].iw * 0.5f) * soft_h;
        s[i].z = cl[2] * s[i].iw * 0.5f + 0.5f;
        s[i].u = v->u * s[i].iw; s[i].v = v->v * s[i].iw;
        for (int k = 0; k < 4; k++) s[i].c[k] = v->c[k] * s[i].iw;
        s[i].ez = -v->z * s[i].iw;
    }
    float area = (s[1].sx - s[0].sx) * (s[2].sy - s[0].sy) - (s[2].sx - s[0].sx) * (s[1].sy - s[0].sy);
    if (fabsf(area) < 1e-6f) return;
    int x0 = (int)floorf(fminf(s[0].sx, fminf(s[1].sx, s[2].sx))), x1 = (int)ceilf(fmaxf(s[0].sx, fmaxf(s[1].sx, s[2].sx)));
    int y0 = (int)floorf(fminf(s[0].sy, fminf(s[1].sy, s[2].sy))), y1 = (int)ceilf(fmaxf(s[0].sy, fmaxf(s[1].sy, s[2].sy)));
    int cx0 = 0, cy0 = 0, cx1 = soft_w, cy1 = soft_h;
    if (gs.scissor) { cx0 = gs.sc[0]; cx1 = gs.sc[0] + gs.sc[2]; cy0 = soft_h - (gs.sc[1] + gs.sc[3]); cy1 = soft_h - gs.sc[1]; }
    if (x0 < cx0) x0 = cx0; if (y0 < cy0) y0 = cy0; if (x1 > cx1) x1 = cx1; if (y1 > cy1) y1 = cy1;
    const Tex *t = gs.tex && gs.tex->px ? gs.tex : NULL;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        float px = x + 0.5f, py = y + 0.5f;
        float w0 = (s[2].sx - s[1].sx) * (py - s[1].sy) - (s[2].sy - s[1].sy) * (px - s[1].sx);
        float w1 = (s[0].sx - s[2].sx) * (py - s[2].sy) - (s[0].sy - s[2].sy) * (px - s[2].sx);
        float w2 = (s[1].sx - s[0].sx) * (py - s[0].sy) - (s[1].sy - s[0].sy) * (px - s[0].sx);
        if (area > 0 ? (w0 < 0 || w1 < 0 || w2 < 0) : (w0 > 0 || w1 > 0 || w2 > 0)) continue;
        w0 /= area; w1 /= area; w2 /= area;
        float z = w0 * s[0].z + w1 * s[1].z + w2 * s[2].z;
        int idx = y * soft_w + x;
        if (gs.depth_test && !(z < zb[idx])) continue;
        float iw = w0 * s[0].iw + w1 * s[1].iw + w2 * s[2].iw, pw = 1 / iw;
        float col[4]; for (int k = 0; k < 4; k++) col[k] = (w0 * s[0].c[k] + w1 * s[1].c[k] + w2 * s[2].c[k]) * pw;
        if (t) {
            float tx[4]; tex_sample(t, (w0 * s[0].u + w1 * s[1].u + w2 * s[2].u) * pw, (w0 * s[0].v + w1 * s[1].v + w2 * s[2].v) * pw, tx);
            if (!t->has_alpha) tx[3] = 1;
            if (gs.tex_env == 0x1E01) memcpy(col, tx, 16);
            else if (gs.tex_env == 0x2101) { for (int k = 0; k < 3; k++) col[k] = col[k] * (1 - tx[3]) + tx[k] * tx[3]; }
            else if (gs.tex_env == 0x0104) { for (int k = 0; k < 3; k++) { col[k] += tx[k]; if (col[k] > 1) col[k] = 1; } col[3] *= tx[3]; }
            else for (int k = 0; k < 4; k++) col[k] *= tx[k];
        }
        if (gs.alpha_test && col[3] <= 0) continue;
        if (gs.fog) {
            float ez = (w0 * s[0].ez + w1 * s[1].ez + w2 * s[2].ez) * pw, f;
            if (gs.fog_mode == 0x2601) f = (gs.fog_end - ez) / (gs.fog_end - gs.fog_start);
            else if (gs.fog_mode == 0x801) f = expf(-(gs.fog_density * ez) * (gs.fog_density * ez));
            else f = expf(-gs.fog_density * ez);
            f = f < 0 ? 0 : f > 1 ? 1 : f;
            for (int k = 0; k < 3; k++) col[k] = col[k] * f + gs.fog_color[k] * (1 - f);
        }
        uint32_t d = soft_fb[idx];
        float dc[4] = { (d & 255) / 255.0f, (d >> 8 & 255) / 255.0f, (d >> 16 & 255) / 255.0f, (d >> 24) / 255.0f };
        if (gs.blend) for (int k = 0; k < 4; k++) { float r = col[k] * bf(gs.blend_src, col, dc, k) + dc[k] * bf(gs.blend_dst, col, dc, k); col[k] = r > 1 ? 1 : r < 0 ? 0 : r; }
        soft_fb[idx] = (uint32_t)(col[0] * 255) | (uint32_t)(col[1] * 255) << 8 | (uint32_t)(col[2] * 255) << 16 | (uint32_t)(col[3] * 255) << 24;
        if (gs.depth_test && gs.depth_mask) zb[idx] = z;
    }
}
