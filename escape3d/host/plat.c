/* Files, pictures, text pictures and settings: what the Android Java side used to do. */
#include "host.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "ext/stb_image.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "ext/stb_truetype.h"

static char dir[512];
void plat_set_dir(const char *d) { snprintf(dir, sizeof dir, "%s", d); }
const char *host_data_dir(void) { return dir; }

uint8_t *plat_read(const char *rel, int *len) {
    char p[1024]; snprintf(p, sizeof p, "%s/%s", dir, rel);
    FILE *f = fopen(p, "rb"); if (!f) { *len = 0; return NULL; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = (uint8_t *)malloc(n + 1);
    if (fread(b, 1, n, f) != (size_t)n) { fclose(f); free(b); *len = 0; return NULL; }
    fclose(f); b[n] = 0; *len = (int)n;
    return b;
}

static int pow2(int x) { int i = 1; while (i < x) i *= 2; return i; }

/* Android decodes to premultiplied RGBA */
static uint8_t *decode(const uint8_t *b, int n, int *w, int *h) {
    int c; uint8_t *p = stbi_load_from_memory(b, n, w, h, &c, 4);
    if (!p) return NULL;
    for (int i = 0; i < *w * *h; i++) { uint8_t *q = p + 4 * i; unsigned a = q[3]; if (a != 255) { q[0] = q[0] * a / 255; q[1] = q[1] * a / 255; q[2] = q[2] * a / 255; } }
    return p;
}
static uint8_t *half(uint8_t *p, int *w, int *h) {
    int nw = *w / 2, nh = *h / 2; uint8_t *o = (uint8_t *)malloc((size_t)nw * nh * 4);
    for (int y = 0; y < nh; y++) for (int x = 0; x < nw; x++) for (int k = 0; k < 4; k++)
        o[(y * nw + x) * 4 + k] = (uint8_t)((p[((2 * y) * *w + 2 * x) * 4 + k] + p[((2 * y) * *w + 2 * x + 1) * 4 + k] +
                                             p[((2 * y + 1) * *w + 2 * x) * 4 + k] + p[((2 * y + 1) * *w + 2 * x + 1) * 4 + k]) / 4);
    free(p); *w = nw; *h = nh; return o;
}
static void flip(uint8_t *p, int w, int h) {
    uint8_t *t = (uint8_t *)malloc(w * 4);
    for (int y = 0; y < h / 2; y++) { memcpy(t, p + y * w * 4, w * 4); memcpy(p + y * w * 4, p + (h - 1 - y) * w * 4, w * 4); memcpy(p + (h - 1 - y) * w * 4, t, w * 4); }
    free(t);
}

uint8_t *plat_load_resource(const char *name, const char *path, int *len, int info[4]) {
    char rel[600]; snprintf(rel, sizeof rel, "%s/%s", path, name);
    int n; uint8_t *b = plat_read(rel, &n);
    if (!b) { *len = 0; return NULL; }
    if (strcmp(path, "res/pvrtex")) { *len = n; return b; }
    /* backgrounds: PNG -> "PNG" + size code + RGBA (like ResourceMgr.pngToTexture) */
    int w, h; uint8_t *p = decode(b, n, &w, &h); free(b);
    if (!p) { *len = 0; return NULL; }
    int pw = pow2(w), ph = pow2(h);
    while (pw > 1024 || ph > 1024) { pw /= 2; ph /= 2; p = half(p, &w, &h); }
    info[0] = pw; info[1] = ph; info[2] = w; info[3] = h;
    uint8_t *o = (uint8_t *)malloc((size_t)w * h * 4 + 4);
    o[0] = 'P'; o[1] = 'N'; o[2] = 'G'; o[3] = w == 512 ? 9 : w == 256 ? 8 : 0;
    memcpy(o + 4, p, (size_t)w * h * 4); free(p);
    *len = w * h * 4 + 4;
    return o;
}

uint8_t *plat_image_texture(const char *name, int *len, int info[4]) {
    char rel[600]; snprintf(rel, sizeof rel, "res/drawable/%s", name);
    int n; uint8_t *b = plat_read(rel, &n);
    if (!b) { host_log("picture %s missing", name); *len = 0; return NULL; }
    int w, h; uint8_t *p = decode(b, n, &w, &h); free(b);
    if (!p) { *len = 0; return NULL; }
    info[0] = pow2(w); info[1] = pow2(h); info[2] = w; info[3] = h;
    flip(p, w, h);
    *len = w * h * 4;
    return p;
}

/* ---------------------------------------------------------------- text pictures */
static stbtt_fontinfo font; static uint8_t *font_data; static int font_ok;
static void font_load(void) {
    if (font_ok) return;
    int n; font_data = plat_read("font.ttf", &n);
    font_ok = font_data && stbtt_InitFont(&font, font_data, 0) ? 1 : -1;
    if (font_ok < 0) host_log("font.ttf missing");
}
/* draw one line of UTF-8 text into an RGBA picture (white, alpha = coverage) */
int text_width(const char *s, float size) {
    font_load(); if (font_ok < 0) return 0;
    float sc = stbtt_ScaleForPixelHeight(&font, size); int x = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) { int adv, lsb; stbtt_GetCodepointHMetrics(&font, *p, &adv, &lsb); x += (int)(adv * sc + 0.5f); }
    return x;
}
void text_draw(uint8_t *img, int w, int h, int x, int baseline, const char *s, float size, uint32_t rgb) {
    font_load(); if (font_ok < 0) return;
    float sc = stbtt_ScaleForPixelHeight(&font, size);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        int cp = *p;
        if (cp >= 0x80) {      /* decode UTF-8 */
            int extra = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1; cp &= 0x3F >> extra;
            while (extra-- && p[1]) cp = (cp << 6) | (*++p & 0x3F);
        }
        int adv, lsb, x0, y0, x1, y1;
        stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
        stbtt_GetCodepointBitmapBox(&font, cp, sc, sc, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0 && gw < 256 && gh < 256) {
            uint8_t g[256 * 256];
            stbtt_MakeCodepointBitmap(&font, g, gw, gh, gw, sc, sc, cp);
            for (int yy = 0; yy < gh; yy++) for (int xx = 0; xx < gw; xx++) {
                int px = x + x0 + xx, py = baseline + y0 + yy;
                if (px < 0 || py < 0 || px >= w || py >= h) continue;
                unsigned a = g[yy * gw + xx]; if (!a) continue;
                uint8_t *q = img + (py * w + px) * 4;
                unsigned na = a + q[3] * (255 - a) / 255;
                for (int k = 0; k < 3; k++) q[k] = (uint8_t)((((rgb >> (8 * k)) & 255) * a + q[k] * (255 - a)) / 255);
                q[3] = (uint8_t)na;
            }
        }
        x += (int)(adv * sc + 0.5f);
    }
}

uint8_t *plat_text_texture(const char *key, float line_h, float fw, float fh, const char *align, float size,
                           int *len, int info[4], int *lines) {
    int w = pow2((int)fw), h = pow2((int)fh);
    uint8_t *img = (uint8_t *)calloc((size_t)w * h, 4);
    int n = 0; const char *const *t = plat_text_lines(key, &n);
    float fs = size > 0 ? size : 15;
    /* English lines are longer than the Korean ones: shrink the text if a line would not fit */
    for (int i = 0; i < n; i++) { int tw = text_width(t[i], fs); if (tw > w - 2) fs = fs * (w - 2) / tw; }
    int y = 0;
    for (int i = 0; i < n; i++) {
        y += (int)line_h;
        int tw = text_width(t[i], fs);
        int x = !strcmp(align, "center") ? (w - tw) / 2 : !strcmp(align, "right") ? w - tw : 0;
        text_draw(img, w, h, x, y - (int)(fs * 0.22f), t[i], fs, 0xFFFFFF);
    }
    /* premultiplied like Android */
    for (int i = 0; i < w * h; i++) { uint8_t *q = img + 4 * i; q[0] = q[0] * q[3] / 255; q[1] = q[1] * q[3] / 255; q[2] = q[2] * q[3] / 255; }
    flip(img, w, h);
    *lines = n;
    info[0] = w; info[1] = h; info[2] = w; info[3] = h;
    *len = w * h * 4;
    return img;
}

/* ---------------------------------------------------------------- settings file */
typedef struct { char k[48]; int v; } Pref;
static Pref prefs[64]; static int nprefs, prefs_loaded;
static void prefs_load(void) {
    if (prefs_loaded) return; prefs_loaded = 1;
    int n; char *b = (char *)plat_read("settings.txt", &n); if (!b) return;
    char *s = b, *line;
    while ((line = strtok(s, "\n")) && nprefs < 64) { s = NULL; char k[48]; int v; if (sscanf(line, "%47s %d", k, &v) == 2) { strcpy(prefs[nprefs].k, k); prefs[nprefs++].v = v; } }
    free(b);
}
int plat_pref_get(const char *key) { prefs_load(); for (int i = 0; i < nprefs; i++) if (!strcmp(prefs[i].k, key)) return prefs[i].v; return 0; }
void plat_pref_set(const char *key, int v) {
    prefs_load();
    int i; for (i = 0; i < nprefs; i++) if (!strcmp(prefs[i].k, key)) break;
    if (i == nprefs) { if (nprefs >= 64) return; snprintf(prefs[nprefs].k, 48, "%s", key); nprefs++; }
    if (prefs[i].v == v && i < nprefs - 1) return;
    prefs[i].v = v;
    char p[600]; snprintf(p, sizeof p, "%s/settings.txt", dir);
    FILE *f = fopen(p, "wb"); if (!f) return;
    for (int k = 0; k < nprefs; k++) fprintf(f, "%s %d\n", prefs[k].k, prefs[k].v);
    fclose(f);
}
