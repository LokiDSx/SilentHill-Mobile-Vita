/* The phone library: the parts of CLDC / MIDP the game uses, implemented natively.
 * Drawing goes into a 240x320 ABGR framebuffer owned by the host (midp_fb). */
#include "jvm.h"
#include "midp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* private copy of stb_image (PNG + JPEG: some phone games store JPEGs named .png) */
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"
char *midp_inflate(const char *buf, int len, int *outlen) { return stbi_zlib_decode_noheader_malloc(buf, len, outlen); }

#if defined(__GNUC__)
uint32_t midp_fb[MIDP_W * MIDP_H] __attribute__((aligned(64)));   /* also a texture for the PSP graphics chip */
#else
uint32_t midp_fb[MIDP_W * MIDP_H];
#endif
int midp_repaint_pending, midp_exit;
Obj *midp_current;                      /* Display.setCurrent target */
char midp_dir[512];                     /* where record stores are saved */
Image *(*midp_image_hook)(const char *name, Image *orig) = NULL;

/* ------------------------------------------------------------- payloads */
enum { NT_SB = 1, NT_VEC, NT_RND, NT_IMG, NT_GFX, NT_FONT, NT_IN, NT_BAOS, NT_RS, NT_THREAD };
typedef struct { int type; } Hdr;
typedef struct { int type; uint16_t *b; int n, cap; } SB;
typedef struct { int type; Obj **v; int n, cap; } Vec;
typedef struct { int type; int64_t seed; } Rnd;
typedef struct { int type; Image *im; } ImgN;
typedef struct { int type; uint32_t col; int cx, cy, cw, ch; int font_bold, font_size; } Gfx;
typedef struct { int type; int size, style; } FontN;
typedef struct { int type; const uint8_t *d; int n, pos; } In;
typedef struct { int type; uint8_t *b; int n, cap; } Baos;
typedef struct { int type; char *name; } RS;
typedef struct { int type; Obj *target; } Thr;

static void *nat(Obj *o, int type) { if (!o || !o->nat || ((Hdr *)o->nat)->type != type) return NULL; return o->nat; }
static void *mk(Obj *o, size_t sz, int type) { Hdr *h = (Hdr *)calloc(1, sz); h->type = type; o->nat = h; return h; }
static Obj *new_lib(const char *cls) { return vm_new(vm_class(cls)); }

void midp_mark(Obj *o) {
    extern void vm_mark_ref(Obj *);
    Hdr *h = (Hdr *)o->nat;
    if (h->type == NT_VEC) { Vec *v = (Vec *)h; for (int i = 0; i < v->n; i++) vm_mark_ref(v->v[i]); }
    else if (h->type == NT_THREAD) vm_mark_ref(((Thr *)h)->target);
}
void midp_free(Obj *o) {
    Hdr *h = (Hdr *)o->nat;
    switch (h->type) {
    case NT_SB: free(((SB *)h)->b); break;
    case NT_VEC: free(((Vec *)h)->v); break;
    case NT_IMG: { Image *im = ((ImgN *)h)->im; if (im) { free(im->px); free(im->runs); free(im->rowoff); free(im); } break; }
    case NT_BAOS: free(((Baos *)h)->b); break;
    case NT_RS: free(((RS *)h)->name); break;
    }
    free(h); o->nat = NULL;
}
void midp_roots(void) { extern void vm_mark_ref(Obj *); vm_mark_ref(midp_current); }

/* ------------------------------------------------------------- font */
static uint8_t *fnt; static int fnt_n; static const uint8_t *fnt_cp, *fnt_bits;
int midp_load_font(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    fnt = (uint8_t *)malloc(n); if (fread(fnt, 1, n, f) != (size_t)n) { fclose(f); return -1; } fclose(f);
    fnt_n = fnt[0] | (fnt[1] << 8); fnt_cp = fnt + 2; fnt_bits = fnt + 2 + fnt_n * 2;
    return 0;
}
static int glyph(uint32_t cp) {
    int lo = 0, hi = fnt_n - 1;
    while (lo <= hi) { int m = (lo + hi) / 2; uint32_t v = fnt_cp[m * 2] | (fnt_cp[m * 2 + 1] << 8); if (v == cp) return m; if (v < cp) lo = m + 1; else hi = m - 1; }
    return -1;
}
static int cw_cache[0x10000];
int midp_char_width(uint16_t c, int bold) {
    if (c == ' ') return 4;
    if (cw_cache[c]) return cw_cache[c];
    int g = glyph(c), right = -1;
    if (g >= 0) for (int r = 0; r < MIDP_FONT_ROWS; r++) {
        unsigned bits = (fnt_bits[g * MIDP_FONT_ROWS * 2 + r * 2] << 8) | fnt_bits[g * MIDP_FONT_ROWS * 2 + r * 2 + 1];
        for (int k = 0; k < 16; k++) if ((bits & (0x8000u >> k)) && k > right) right = k;
    }
    int w = g < 0 ? 6 : (right < 0 ? 4 : right + 2);
    if (c >= 0x2E80) w = 12;               /* CJK cells */
    cw_cache[c] = w; return w;   /* bold is drawn as an overstrike inside the same advance */
}
static uint32_t cur_col = 0xFF000000u;
static int clipx0, clipy0, clipx1 = MIDP_W, clipy1 = MIDP_H;
static inline void px(int x, int y, uint32_t c) { if (x >= clipx0 && x < clipx1 && y >= clipy0 && y < clipy1) midp_fb[y * MIDP_W + x] = c; }
void midp_draw_glyph(int x, int y, uint16_t c, uint32_t col, int bold) {
    int g = glyph(c); if (g < 0) return;
    for (int r = 0; r < MIDP_FONT_ROWS; r++) {
        unsigned bits = (fnt_bits[g * MIDP_FONT_ROWS * 2 + r * 2] << 8) | fnt_bits[g * MIDP_FONT_ROWS * 2 + r * 2 + 1];
        for (int k = 0; k < 16; k++) if (bits & (0x8000u >> k)) { px(x + k, y + r, col); if (bold) px(x + k + 1, y + r, col); }
    }
}

/* ------------------------------------------------------------- graphics */
static Gfx *gfx_of(Obj *g) { return (Gfx *)nat(g, NT_GFX); }
static void apply_clip(Gfx *g) {
    clipx0 = g->cx < 0 ? 0 : g->cx; clipy0 = g->cy < 0 ? 0 : g->cy;
    clipx1 = g->cx + g->cw > MIDP_W ? MIDP_W : g->cx + g->cw; clipy1 = g->cy + g->ch > MIDP_H ? MIDP_H : g->cy + g->ch;
    cur_col = g->col;
}
static Obj *the_gfx;
Obj *midp_graphics(void) {
    if (!the_gfx) {
        the_gfx = new_lib("javax/microedition/lcdui/Graphics");
        Gfx *g = (Gfx *)mk(the_gfx, sizeof(Gfx), NT_GFX); g->cw = MIDP_W; g->ch = MIDP_H; g->col = 0xFF000000u;
        extern void vm_root(Obj *); vm_root(the_gfx);
    }
    Gfx *g = gfx_of(the_gfx); g->cx = 0; g->cy = 0; g->cw = MIDP_W; g->ch = MIDP_H;   /* fresh clip for each paint */
    return the_gfx;
}
static uint32_t rgb(int c) { return 0xFF000000u | ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF); }

uint32_t (*midp_clock)(void); uint32_t midp_t_text, midp_t_gc, midp_t_blit, midp_t_fill, midp_n_blit, midp_px_blit;
static void blit_impl(Image *im, int sx, int sy, int w, int h, int tr, int dx, int dy, int anchor);
static void blit(Image *im, int sx, int sy, int w, int h, int tr, int dx, int dy, int anchor) {
    uint32_t t = midp_clock ? midp_clock() : 0;
    blit_impl(im, sx, sy, w, h, tr, dx, dy, anchor);
    if (midp_clock) midp_t_blit += midp_clock() - t;
    midp_n_blit++; midp_px_blit += (uint32_t)(w * h);
}
/* each image row as runs of transparent / opaque / see-through pixels, so the common unrotated
   draw can skip and copy whole stretches (a big saving on the PSP) */
enum { RUN_SKIP = 0, RUN_COPY = 1, RUN_BLEND = 2 };
static void build_runs(Image *im) {
    size_t cap = (size_t)im->h * 4 + 16, n = 0;
    uint32_t *r = (uint32_t *)malloc(cap * 4);
    im->rowoff = (uint32_t *)malloc((size_t)(im->h + 1) * 4);
    for (int y = 0; y < im->h; y++) {
        im->rowoff[y] = (uint32_t)n;
        const uint32_t *p = &im->px[y * im->w];
        int x = 0;
        while (x < im->w) {
            unsigned a = p[x] >> 24; int t = a == 0 ? RUN_SKIP : a == 255 ? RUN_COPY : RUN_BLEND;
            int x1 = x + 1;
            while (x1 < im->w) { unsigned b = p[x1] >> 24; int t1 = b == 0 ? RUN_SKIP : b == 255 ? RUN_COPY : RUN_BLEND; if (t1 != t) break; x1++; }
            if (n + 1 >= cap) { cap *= 2; r = (uint32_t *)realloc(r, cap * 4); }
            r[n++] = ((uint32_t)t << 30) | (uint32_t)(x1 - x);
            x = x1;
        }
    }
    im->rowoff[im->h] = (uint32_t)n;
    im->runs = r;
}
static inline uint32_t blend_px(uint32_t s, uint32_t o) {
    unsigned a = s >> 24; a += a >> 7; unsigned ia = 256 - a;
    uint32_t rb = ((s & 0xFF00FFu) * a + (o & 0xFF00FFu) * ia) >> 8 & 0xFF00FFu;
    uint32_t g = ((s & 0xFF00u) * a + (o & 0xFF00u) * ia) >> 8 & 0xFF00u;
    return 0xFF000000u | rb | g;
}
static void blit_impl(Image *im, int sx, int sy, int w, int h, int tr, int dx, int dy, int anchor) {
    int rot = tr == 5 || tr == 6 || tr == 7 || tr == 4;
    int W = rot ? h : w, H = rot ? w : h;
    if (anchor == 0) anchor = 16 | 4;
    if (anchor & 1) dx -= W / 2; else if (anchor & 8) dx -= W;
    if (anchor & 2) dy -= H / 2; else if (anchor & 32) dy -= H;
    /* source position is linear in the destination position: u = u0 + x*ux + y*uy, v likewise */
    int u0 = 0, ux = 1, uy = 0, v0 = 0, vx = 0, vy = 1;
    switch (tr) {
    default: break;
    case 2: u0 = w - 1; ux = -1; break;
    case 3: u0 = w - 1; ux = -1; v0 = h - 1; vy = -1; break;
    case 1: v0 = h - 1; vy = -1; break;
    case 5: ux = 0; uy = 1; v0 = h - 1; vx = -1; vy = 0; break;
    case 6: u0 = w - 1; ux = 0; uy = -1; vx = 1; vy = 0; break;
    case 7: u0 = w - 1; ux = 0; uy = -1; v0 = h - 1; vx = -1; vy = 0; break;
    case 4: ux = 0; uy = 1; vx = 1; vy = 0; break;
    }
    u0 += sx; v0 += sy;
    int x0 = clipx0 - dx, x1 = clipx1 - dx, y0 = clipy0 - dy, y1 = clipy1 - dy;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
    if (x0 < 0) x0 = 0; if (dx + x1 > MIDP_W) x1 = MIDP_W - dx; if (dy + y1 > MIDP_H) y1 = MIDP_H - dy;
    if (dx + x0 < 0) x0 = -dx; if (dy + y0 < 0) y0 = -dy;
    const int iw = im->w, ih = im->h; const uint32_t *px = im->px;
    if (tr == 0) {
        /* unrotated: keep to the image, then walk each row's runs */
        if (x0 < -u0) x0 = -u0; if (x1 > iw - u0) x1 = iw - u0;
        if (y0 < -v0) y0 = -v0; if (y1 > ih - v0) y1 = ih - v0;
        if (x0 >= x1 || y0 >= y1) return;
        if (!im->runs) build_runs(im);
        for (int y = y0; y < y1; y++) {
            int v = v0 + y, us = u0 + x0, ue = u0 + x1;
            uint32_t *drow = &midp_fb[(dy + y) * MIDP_W]; const int off = dx - u0;   /* source column u -> drow[u + off] */
            const uint32_t *sp = &px[v * iw];
            const uint32_t *r = &im->runs[im->rowoff[v]], *re = &im->runs[im->rowoff[v + 1]];
            int rs = 0;
            for (; r < re && rs < ue; r++) {
                int len = (int)(*r & 0x3FFFFFFFu), t = (int)(*r >> 30), a0 = rs, a1 = rs + len;
                rs = a1;
                if (t == RUN_SKIP || a1 <= us) continue;
                if (a0 < us) a0 = us; if (a1 > ue) a1 = ue;
                uint32_t *d = drow + off + a0; const uint32_t *q = sp + a0; int n = a1 - a0;
                if (t == RUN_COPY) memcpy(d, q, (size_t)n * 4);
                else for (int k = 0; k < n; k++) d[k] = blend_px(q[k], d[k]);
            }
        }
        return;
    }
    for (int y = y0; y < y1; y++) {
        uint32_t *d = &midp_fb[(dy + y) * MIDP_W + dx];
        int u = u0 + x0 * ux + y * uy, v = v0 + x0 * vx + y * vy;
        for (int x = x0; x < x1; x++, u += ux, v += vx) {
            if ((unsigned)u >= (unsigned)iw || (unsigned)v >= (unsigned)ih) continue;
            uint32_t s = px[v * iw + u]; unsigned a = s >> 24;
            if (!a) continue;
            if (a == 255) { d[x] = s; continue; }
            uint32_t o = d[x]; a += a >> 7; unsigned ia = 256 - a;
            uint32_t rb = ((s & 0xFF00FFu) * a + (o & 0xFF00FFu) * ia) >> 8 & 0xFF00FFu;
            uint32_t g = ((s & 0xFF00u) * a + (o & 0xFF00u) * ia) >> 8 & 0xFF00u;
            d[x] = 0xFF000000u | rb | g;
        }
    }
}

Image *midp_decode_png(const uint8_t *b, int len) {
    int w, h, comp; uint8_t *p = stbi_load_from_memory(b, len, &w, &h, &comp, 4);
    if (!p) return NULL;
    Image *im = (Image *)calloc(1, sizeof(Image)); im->w = w; im->h = h; im->px = (uint32_t *)p;
    return im;
}

/* ------------------------------------------------------------- natives */
#define N(name) static int name(Thread *t, Val *a, Val *r)
#define UNUSED (void)t; (void)a; (void)r
#define STR(o) STR_C(o)

/* java.lang.Object / Class / Throwable */
N(obj_init) { UNUSED; return N_OK; }
N(obj_getClass) { UNUSED; r->a = vm_class_obj(a[0].a->cls); return N_OK; }
N(obj_notify) { UNUSED; return N_OK; }
N(thr_print) { UNUSED; vm_log("exception: %s", a[0].a ? a[0].a->cls->name : "?"); return N_OK; }
N(cls_getRes) {
    (void)t; char *nm = vm_str_to_utf8(a[1].a); int len;
    const uint8_t *d = vm_resource(nm, &len); free(nm);
    if (!d) { r->a = NULL; return N_OK; }
    Obj *o = new_lib("java/io/InputStream"); In *in = (In *)mk(o, sizeof(In), NT_IN); in->d = d; in->n = len;
    r->a = o; return N_OK;
}

/* String */
static Obj *mkstr(const uint16_t *s, int n) { return vm_str(s, n); }
static void str_fill(Obj *o, const uint16_t *s, int n) {   /* turn a `new String` object into a string */
    o->kind = K_STR; o->nat = malloc((size_t)n * 2 + 2); o->len = n; if (n) memcpy(o->nat, s, (size_t)n * 2);
}
N(str_init_s) { (void)r; if (!a[1].a) { vm_throw(t, "java/lang/NullPointerException", NULL); return N_THROW; } str_fill(a[0].a, STR(a[1].a), a[1].a->len); return N_OK; }
N(str_init_sb) { (void)r; SB *b = (SB *)nat(a[1].a, NT_SB); if (!b) { vm_throw(t, "java/lang/NullPointerException", NULL); return N_THROW; } str_fill(a[0].a, b->b, b->n); return N_OK; }
N(str_init_b) {
    (void)r; Obj *arr = a[1].a; if (!arr) { vm_throw(t, "java/lang/NullPointerException", NULL); return N_THROW; }
    uint16_t *u = (uint16_t *)malloc((size_t)arr->len * 2 + 2); int k = 0; const uint8_t *p = (const uint8_t *)ARR_B(arr), *e = p + arr->len;
    while (p < e) {
        uint32_t c = *p++;
        if ((c & 0xE0) == 0xC0 && p < e) { c = ((c & 31) << 6) | (*p++ & 63); }
        else if ((c & 0xF0) == 0xE0 && p + 1 < e) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        u[k++] = (uint16_t)c;
    }
    str_fill(a[0].a, u, k); free(u); return N_OK;
}
N(str_charAt) { int i = a[1].i; if (i < 0 || i >= a[0].a->len) { vm_throw(t, "java/lang/StringIndexOutOfBoundsException", NULL); return N_THROW; } r->i = STR(a[0].a)[i]; return N_OK; }
N(str_equals) { (void)t; Obj *x = a[0].a, *y = a[1].a; r->i = y && y->kind == K_STR && x->len == y->len && !memcmp(STR(x), STR(y), (size_t)x->len * 2); return N_OK; }
N(str_indexOf) { (void)t; Obj *s = a[0].a; r->i = -1; for (int i = 0; i < s->len; i++) if (STR(s)[i] == (uint16_t)a[1].i) { r->i = i; break; } return N_OK; }
N(str_length) { (void)t; r->i = a[0].a->len; return N_OK; }
N(str_startsWith) { (void)t; Obj *s = a[0].a, *p = a[1].a; r->i = p && p->len <= s->len && !memcmp(STR(s), STR(p), (size_t)p->len * 2); return N_OK; }
N(str_sub1) { Obj *s = a[0].a; int b = a[1].i; if (b < 0 || b > s->len) { vm_throw(t, "java/lang/StringIndexOutOfBoundsException", NULL); return N_THROW; } r->a = mkstr(STR(s) + b, s->len - b); return N_OK; }
N(str_sub2) { Obj *s = a[0].a; int b = a[1].i, e = a[2].i; if (b < 0 || e > s->len || b > e) { vm_throw(t, "java/lang/StringIndexOutOfBoundsException", NULL); return N_THROW; } r->a = mkstr(STR(s) + b, e - b); return N_OK; }
N(str_toCharArray) { (void)t; Obj *s = a[0].a; Obj *c = vm_new_array(K_ARR_C, s->len, NULL); memcpy(ARR_C(c), STR(s), (size_t)s->len * 2); r->a = c; return N_OK; }
N(str_toLower) { (void)t; Obj *s = a[0].a; uint16_t *u = (uint16_t *)malloc((size_t)s->len * 2 + 2); for (int i = 0; i < s->len; i++) { uint16_t c = STR(s)[i]; u[i] = (c >= 'A' && c <= 'Z') ? c + 32 : c; } r->a = mkstr(u, s->len); free(u); return N_OK; }
static Obj *int_str(int v) { char b[16]; snprintf(b, sizeof b, "%d", v); return vm_str_utf8(b); }
N(str_valueOfI) { (void)t; r->a = int_str(a[0].i); return N_OK; }
N(int_parse) {
    Obj *s = a[0].a; if (!s || !s->len) { vm_throw(t, "java/lang/NumberFormatException", NULL); return N_THROW; }
    int i = 0, neg = 0; int64_t v = 0;
    if (STR(s)[0] == '-') { neg = 1; i = 1; }
    if (i >= s->len) { vm_throw(t, "java/lang/NumberFormatException", NULL); return N_THROW; }
    for (; i < s->len; i++) { uint16_t c = STR(s)[i]; if (c < '0' || c > '9') { vm_throw(t, "java/lang/NumberFormatException", NULL); return N_THROW; } v = v * 10 + (c - '0'); }
    r->i = (int32_t)(neg ? -v : v); return N_OK;
}

/* StringBuffer */
static SB *sb_of(Obj *o) { SB *b = (SB *)nat(o, NT_SB); if (!b) { b = (SB *)mk(o, sizeof(SB), NT_SB); } return b; }
static void sb_add(SB *b, const uint16_t *s, int n) {
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 16; b->b = (uint16_t *)realloc(b->b, (size_t)b->cap * 2); }
    memcpy(b->b + b->n, s, (size_t)n * 2); b->n += n;
}
N(sb_init) { UNUSED; SB *b = sb_of(a[0].a); b->cap = 16; b->b = (uint16_t *)malloc(32); return N_OK; }
N(sb_appS) { (void)t; SB *b = sb_of(a[0].a); Obj *s = a[1].a; if (s) sb_add(b, STR(s), s->len); else { static const uint16_t nl[] = { 'n', 'u', 'l', 'l' }; sb_add(b, nl, 4); } r->a = a[0].a; return N_OK; }
N(sb_appI) { (void)t; SB *b = sb_of(a[0].a); char tmp[16]; int n = snprintf(tmp, sizeof tmp, "%d", a[1].i); uint16_t u[16]; for (int i = 0; i < n; i++) u[i] = (uint8_t)tmp[i]; sb_add(b, u, n); r->a = a[0].a; return N_OK; }
N(sb_appC) { (void)t; SB *b = sb_of(a[0].a); uint16_t c = (uint16_t)a[1].i; sb_add(b, &c, 1); r->a = a[0].a; return N_OK; }
N(sb_cap) { (void)t; r->i = sb_of(a[0].a)->cap; return N_OK; }
N(sb_delete) {
    (void)t; SB *b = sb_of(a[0].a); int s = a[1].i, e = a[2].i;
    if (e > b->n) e = b->n; if (s < 0) s = 0;
    if (s < e) { memmove(b->b + s, b->b + e, (size_t)(b->n - e) * 2); b->n -= e - s; }
    r->a = a[0].a; return N_OK;
}
N(sb_toString) { (void)t; SB *b = sb_of(a[0].a); r->a = mkstr(b->b, b->n); return N_OK; }

/* System / Thread / Random / Vector / Date */
N(sys_time) { UNUSED; r->l = vm_now; return N_OK; }
N(sys_gc) { UNUSED; return N_OK; }
static void print_obj(Obj *s, int nl) { char *u = s ? vm_str_to_utf8(s) : strdup("null"); vm_log("%s%s", u, nl ? "" : ""); free(u); }
N(ps_printS) { UNUSED; print_obj(a[1].a, 0); return N_OK; }
N(ps_printlnS) { UNUSED; print_obj(a[1].a, 1); return N_OK; }
N(ps_printlnI) { UNUSED; (void)a; return N_OK; }
N(ps_println) { UNUSED; return N_OK; }
N(th_init) { UNUSED; Thr *h = (Thr *)mk(a[0].a, sizeof(Thr), NT_THREAD); h->target = a[1].a; return N_OK; }
N(th_start) {
    (void)r; (void)t; Thr *h = (Thr *)nat(a[0].a, NT_THREAD); if (!h || !h->target) return N_OK;
    Method *m = vm_find_method(h->target->cls, "run", "()V"); if (!m) return N_OK;
    Thread *nt = vm_thread_new(); nt->thread_obj = a[0].a;
    nt->stack[0].a = h->target; vm_push_frame(nt, m, nt->stack);
    nt->wake_ms = 0;
    return N_OK;
}
N(th_sleep) { (void)r; int64_t ms = a[0].l; if (ms < 0) ms = 0; t->wake_ms = vm_now + (uint32_t)ms; if (!t->wake_ms) t->wake_ms = 1; return N_YIELD; }
N(rnd_init) { UNUSED; Rnd *x = (Rnd *)mk(a[0].a, sizeof(Rnd), NT_RND); x->seed = ((int64_t)vm_now * 6364136223846793005LL + 0x1234567) ; x->seed = (x->seed ^ 0x5DEECE66DLL) & ((1LL << 48) - 1); return N_OK; }
N(rnd_nextInt) {
    (void)t; Rnd *x = (Rnd *)nat(a[0].a, NT_RND); if (!x) { r->i = rand(); return N_OK; }
    x->seed = (x->seed * 0x5DEECE66DLL + 0xBLL) & ((1LL << 48) - 1);
    r->i = (int32_t)(x->seed >> 16); return N_OK;
}
static Vec *vec_of(Obj *o) { Vec *v = (Vec *)nat(o, NT_VEC); if (!v) v = (Vec *)mk(o, sizeof(Vec), NT_VEC); return v; }
N(vec_init) { UNUSED; vec_of(a[0].a); return N_OK; }
N(vec_add) { UNUSED; Vec *v = vec_of(a[0].a); if (v->n == v->cap) { v->cap = v->cap ? v->cap * 2 : 8; v->v = (Obj **)realloc(v->v, v->cap * sizeof(Obj *)); } v->v[v->n++] = a[1].a; return N_OK; }
N(vec_at) { Vec *v = vec_of(a[0].a); if (a[1].i < 0 || a[1].i >= v->n) { vm_throw(t, "java/lang/ArrayIndexOutOfBoundsException", NULL); return N_THROW; } r->a = v->v[a[1].i]; return N_OK; }
N(vec_size) { (void)t; r->i = vec_of(a[0].a)->n; return N_OK; }

/* streams */
static In *in_of(Obj *o) { return (In *)nat(o, NT_IN); }
N(in_read) { (void)t; In *in = in_of(a[0].a); r->i = (in && in->pos < in->n) ? in->d[in->pos++] : -1; return N_OK; }
N(in_readArr) {
    (void)t; In *in = in_of(a[0].a); Obj *b = a[1].a; if (!in || in->pos >= in->n) { r->i = -1; return N_OK; }
    int n = in->n - in->pos; if (n > b->len) n = b->len; memcpy(ARR_B(b), in->d + in->pos, n); in->pos += n; r->i = n; return N_OK;
}
N(in_close) { UNUSED; return N_OK; }
N(dis_init) { UNUSED; In *src = in_of(a[1].a); In *in = (In *)mk(a[0].a, sizeof(In), NT_IN); if (src) { *in = *src; src->pos = src->n; in->type = NT_IN; } return N_OK; }
N(dis_rub) { In *in = in_of(a[0].a); if (!in || in->pos >= in->n) { vm_throw(t, "java/io/EOFException", NULL); return N_THROW; } r->i = in->d[in->pos++]; return N_OK; }
N(dis_readFully) {
    (void)r; In *in = in_of(a[0].a); Obj *b = a[1].a;
    if (!in || in->n - in->pos < b->len) { vm_throw(t, "java/io/EOFException", NULL); return N_THROW; }
    memcpy(ARR_B(b), in->d + in->pos, b->len); in->pos += b->len; return N_OK;
}
N(isr_read) {        /* UTF-8 reader */
    (void)t; In *in = in_of(a[0].a); if (!in || in->pos >= in->n) { r->i = -1; return N_OK; }
    uint32_t c = in->d[in->pos++];
    if ((c & 0xE0) == 0xC0 && in->pos < in->n) c = ((c & 31) << 6) | (in->d[in->pos++] & 63);
    else if ((c & 0xF0) == 0xE0 && in->pos + 1 < in->n) { c = ((c & 15) << 12) | ((in->d[in->pos] & 63) << 6) | (in->d[in->pos + 1] & 63); in->pos += 2; }
    r->i = (int)c; return N_OK;
}
static Baos *baos_of(Obj *o) { Baos *b = (Baos *)nat(o, NT_BAOS); if (!b) b = (Baos *)mk(o, sizeof(Baos), NT_BAOS); return b; }
N(baos_init) { UNUSED; baos_of(a[0].a); return N_OK; }
N(baos_write) {
    (void)t; (void)r; Baos *b = baos_of(a[0].a); Obj *arr = a[1].a; int off = a[2].i, n = a[3].i;
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 64; b->b = (uint8_t *)realloc(b->b, b->cap); }
    memcpy(b->b + b->n, ARR_B(arr) + off, n); b->n += n; return N_OK;
}
N(baos_toBytes) { (void)t; Baos *b = baos_of(a[0].a); Obj *o = vm_new_array(K_ARR_B, b->n, NULL); memcpy(ARR_B(o), b->b, b->n); r->a = o; return N_OK; }

/* lcdui: Display, Canvas, Font, Image, Graphics */
static Obj *the_display;

void midp_reset(void) {
    free(fnt); fnt = NULL; fnt_n = 0;
    midp_exit = midp_repaint_pending = 0;
    midp_current = NULL; the_gfx = NULL; the_display = NULL;
    cur_col = 0xFF000000u; clipx0 = clipy0 = 0; clipx1 = MIDP_W; clipy1 = MIDP_H;
}
N(disp_get) { UNUSED; if (!the_display) { the_display = new_lib("javax/microedition/lcdui/Display"); extern void vm_root(Obj *); vm_root(the_display); } r->a = the_display; return N_OK; }
N(disp_setCurrent) { UNUSED; midp_current = a[1].a; midp_repaint_pending = 1; return N_OK; }
N(canvas_init) { UNUSED; return N_OK; }
N(canvas_repaint) { UNUSED; midp_repaint_pending = 1; return N_OK; }
N(canvas_full) { UNUSED; return N_OK; }
N(canvas_service) {
    (void)r; Obj *self = a[0].a;
    Method *pm = vm_find_method(self->cls, "paint", "(Ljavax/microedition/lcdui/Graphics;)V");
    if (!pm || !midp_repaint_pending) return N_OK;
    midp_repaint_pending = 0;
    Frame *cf = &t->frames[t->depth - 1];
    cf->sp = a;                               /* pop serviceRepaints' args, then call paint(g) in their place */
    a[0].a = self; a[1].a = midp_graphics(); apply_clip(gfx_of(a[1].a));
    return vm_push_frame(t, pm, a);
}
N(font_get) { UNUSED; Obj *o = new_lib("javax/microedition/lcdui/Font"); FontN *f = (FontN *)mk(o, sizeof(FontN), NT_FONT); f->style = a[1].i; f->size = a[2].i; r->a = o; return N_OK; }
N(font_height) { UNUSED; FontN *f = (FontN *)nat(a[0].a, NT_FONT); r->i = MIDP_FONT_H + (f && f->size == 16 ? 2 : 0); return N_OK; }
N(font_charsWidth) {
    (void)t; FontN *f = (FontN *)nat(a[0].a, NT_FONT); Obj *c = a[1].a; int off = a[2].i, n = a[3].i, w = 0, bold = f && (f->style & 1);
    for (int i = 0; i < n; i++) w += midp_char_width(ARR_C(c)[off + i], bold);
    r->i = w; return N_OK;
}
static Image *img_of(Obj *o) { ImgN *n = (ImgN *)nat(o, NT_IMG); return n ? n->im : NULL; }
N(img_create) {
    char *nm = vm_str_to_utf8(a[0].a); int len;
    const uint8_t *d = vm_resource(nm, &len);
    Image *im = d ? midp_decode_png(d, len) : NULL;
    if (im && midp_image_hook) im = midp_image_hook(nm[0] == '/' ? nm + 1 : nm, im);
    if (!im) vm_log("image not found: %s", nm);
    free(nm);
    if (!im) { vm_throw(t, "java/io/IOException", NULL); return N_THROW; }
    Obj *o = new_lib("javax/microedition/lcdui/Image"); ImgN *n = (ImgN *)mk(o, sizeof(ImgN), NT_IMG); n->im = im;
    r->a = o; return N_OK;
}
N(img_w) { (void)t; Image *im = img_of(a[0].a); r->i = im ? im->w : 0; return N_OK; }
N(img_h) { (void)t; Image *im = img_of(a[0].a); r->i = im ? im->h : 0; return N_OK; }
N(g_setColorI) { UNUSED; Gfx *g = gfx_of(a[0].a); g->col = rgb(a[1].i); cur_col = g->col; return N_OK; }
N(g_setColor3) { UNUSED; Gfx *g = gfx_of(a[0].a); g->col = rgb(((a[1].i & 255) << 16) | ((a[2].i & 255) << 8) | (a[3].i & 255)); cur_col = g->col; return N_OK; }
N(g_setClip) { UNUSED; Gfx *g = gfx_of(a[0].a); g->cx = a[1].i; g->cy = a[2].i; g->cw = a[3].i; g->ch = a[4].i; apply_clip(g); return N_OK; }
N(g_setFont) { UNUSED; Gfx *g = gfx_of(a[0].a); FontN *f = (FontN *)nat(a[1].a, NT_FONT); g->font_bold = f && (f->style & 1); g->font_size = f ? f->size : 0; return N_OK; }
N(g_fillRect) {
    UNUSED; apply_clip(gfx_of(a[0].a));
    int x0 = a[1].i, y0 = a[2].i, x1 = x0 + a[3].i, y1 = y0 + a[4].i;
    if (x0 < clipx0) x0 = clipx0; if (y0 < clipy0) y0 = clipy0; if (x1 > clipx1) x1 = clipx1; if (y1 > clipy1) y1 = clipy1;
    uint32_t t0 = midp_clock ? midp_clock() : 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) midp_fb[y * MIDP_W + x] = cur_col;
    if (midp_clock) midp_t_fill += midp_clock() - t0;
    return N_OK;
}
static void line(int x0, int y0, int x1, int y1) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (;;) { px(x0, y0, cur_col); if (x0 == x1 && y0 == y1) break; int e2 = 2 * err; if (e2 >= dy) { err += dy; x0 += sx; } if (e2 <= dx) { err += dx; y0 += sy; } }
}
N(g_drawLine) { UNUSED; apply_clip(gfx_of(a[0].a)); line(a[1].i, a[2].i, a[3].i, a[4].i); return N_OK; }
N(g_drawRect) {
    UNUSED; apply_clip(gfx_of(a[0].a)); int x = a[1].i, y = a[2].i, w = a[3].i, h = a[4].i;
    line(x, y, x + w, y); line(x, y + h, x + w, y + h); line(x, y, x, y + h); line(x + w, y, x + w, y + h); return N_OK;
}
N(g_drawImage) {
    UNUSED; Image *im = img_of(a[1].a); if (!im) { vm_throw(t, "java/lang/NullPointerException", NULL); return N_THROW; }
    apply_clip(gfx_of(a[0].a)); blit(im, 0, 0, im->w, im->h, 0, a[2].i, a[3].i, a[4].i); return N_OK;
}
N(g_drawRegion) {
    UNUSED; Image *im = img_of(a[1].a); if (!im) { vm_throw(t, "java/lang/NullPointerException", NULL); return N_THROW; }
    apply_clip(gfx_of(a[0].a)); blit(im, a[2].i, a[3].i, a[4].i, a[5].i, a[6].i, a[7].i, a[8].i, a[9].i); return N_OK;
}
N(g_drawString) {
    UNUSED; Gfx *g = gfx_of(a[0].a); Obj *s = a[1].a; if (!s) return N_OK;
    apply_clip(g);
    int w = 0; for (int i = 0; i < s->len; i++) w += midp_char_width(STR(s)[i], g->font_bold);
    int x = a[2].i, y = a[3].i, an = a[4].i; if (an == 0) an = 16 | 4;
    if (an & 1) x -= w / 2; else if (an & 8) x -= w;
    if (an & 64) y -= MIDP_FONT_ASCENT; else if (an & 32) y -= MIDP_FONT_H;
    uint32_t t0 = midp_clock ? midp_clock() : 0;
    for (int i = 0; i < s->len; i++) { uint16_t c = STR(s)[i]; midp_draw_glyph(x, y, c, cur_col, g->font_bold); x += midp_char_width(c, g->font_bold); }
    if (midp_clock) midp_t_text += midp_clock() - t0;
    return N_OK;
}

/* midlet / rms / messaging */
N(midlet_init) { UNUSED; return N_OK; }
N(midlet_destroyed) { UNUSED; midp_exit = 1; return N_EXIT; }
N(midlet_platformReq) { UNUSED; r->i = 0; return N_OK; }
N(date_init) { UNUSED; return N_OK; }
N(conn_open) { UNUSED; vm_throw(t, "java/io/IOException", NULL); return N_THROW; }
N(conn_close) { UNUSED; return N_OK; }
static void rs_path(char *out, size_t n, const char *name) { snprintf(out, n, "%s/rms_%s.dat", midp_dir, name); }
N(rs_open) {
    char *nm = vm_str_to_utf8(a[0].a); char p[700]; rs_path(p, sizeof p, nm);
    FILE *f = fopen(p, "rb");
    if (!f) {
        if (!a[1].i) { free(nm); vm_throw(t, "javax/microedition/rms/RecordStoreNotFoundException", NULL); return N_THROW; }
        f = fopen(p, "wb"); if (f) fclose(f);
    } else fclose(f);
    Obj *o = new_lib("javax/microedition/rms/RecordStore"); RS *rs = (RS *)mk(o, sizeof(RS), NT_RS); rs->name = nm;
    r->a = o; return N_OK;
}
static uint8_t *rs_load(const char *name, long *len) {
    char p[700]; rs_path(p, sizeof p, name); FILE *f = fopen(p, "rb"); if (!f) { *len = 0; return NULL; }
    fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = (uint8_t *)malloc(*len + 1); if (fread(b, 1, *len, f) != (size_t)*len) *len = 0; fclose(f); return b;
}
/* file format: repeated [u32 length][bytes]; record ids start at 1 */
N(rs_getRecord) {
    RS *rs = (RS *)nat(a[0].a, NT_RS); long n; uint8_t *b = rs ? rs_load(rs->name, &n) : NULL; long p = 0; int id = 1;
    while (b && p + 4 <= n) {
        uint32_t l = b[p] | (b[p + 1] << 8) | (b[p + 2] << 16) | ((uint32_t)b[p + 3] << 24);
        if (id == a[1].i && p + 4 + (long)l <= n) { Obj *o = vm_new_array(K_ARR_B, (int)l, NULL); memcpy(ARR_B(o), b + p + 4, l); free(b); r->a = o; return N_OK; }
        p += 4 + l; id++;
    }
    free(b); vm_throw(t, "javax/microedition/rms/InvalidRecordIDException", NULL); return N_THROW;
}
N(rs_addRecord) {
    (void)t; RS *rs = (RS *)nat(a[0].a, NT_RS); if (!rs) return N_OK;
    long n; uint8_t *b = rs_load(rs->name, &n); long p = 0; int id = 1;
    while (b && p + 4 <= n) { uint32_t l = b[p] | (b[p + 1] << 8) | (b[p + 2] << 16) | ((uint32_t)b[p + 3] << 24); p += 4 + l; id++; }
    free(b);
    char path[700]; rs_path(path, sizeof path, rs->name); FILE *f = fopen(path, "ab");
    if (f) { uint32_t l = (uint32_t)a[3].i; uint8_t h[4] = { l & 255, (l >> 8) & 255, (l >> 16) & 255, l >> 24 }; fwrite(h, 1, 4, f); fwrite(ARR_B(a[1].a) + a[2].i, 1, l, f); fclose(f); }
    r->i = id; return N_OK;
}
N(rs_close) { UNUSED; return N_OK; }
N(rs_delete) {
    char *nm = vm_str_to_utf8(a[0].a); char p[700]; rs_path(p, sizeof p, nm); free(nm); (void)r;
    if (remove(p) != 0) { vm_throw(t, "javax/microedition/rms/RecordStoreNotFoundException", NULL); return N_THROW; }
    return N_OK;
}
N(msg_noop) { UNUSED; return N_OK; }

int midp_static(const char *cls, const char *field, Val *out) {
    if (!strcmp(cls, "java/lang/System") && (!strcmp(field, "out") || !strcmp(field, "err"))) {
        out->a = new_lib("java/io/PrintStream"); extern void vm_root(Obj *); vm_root(out->a); return 1;
    }
    return 0;
}

static const struct { const char *cls, *name, *desc; NativeFn fn; } table[] = {
    { "java/lang/Object", "<init>", "()V", obj_init }, { "java/lang/Object", "getClass", "()Ljava/lang/Class;", obj_getClass },
    { "java/lang/Object", "notifyAll", "()V", obj_notify }, { "java/lang/Object", "notify", "()V", obj_notify },
    { "java/lang/Throwable", "printStackTrace", "()V", thr_print },
    { "java/lang/Class", "getResourceAsStream", "(Ljava/lang/String;)Ljava/io/InputStream;", cls_getRes },
    { "java/lang/String", "<init>", "(Ljava/lang/String;)V", str_init_s }, { "java/lang/String", "<init>", "(Ljava/lang/StringBuffer;)V", str_init_sb },
    { "java/lang/String", "<init>", "([B)V", str_init_b },
    { "java/lang/String", "charAt", "(I)C", str_charAt }, { "java/lang/String", "equals", "(Ljava/lang/Object;)Z", str_equals },
    { "java/lang/String", "indexOf", "(I)I", str_indexOf }, { "java/lang/String", "length", "()I", str_length },
    { "java/lang/String", "startsWith", "(Ljava/lang/String;)Z", str_startsWith },
    { "java/lang/String", "substring", "(I)Ljava/lang/String;", str_sub1 }, { "java/lang/String", "substring", "(II)Ljava/lang/String;", str_sub2 },
    { "java/lang/String", "toCharArray", "()[C", str_toCharArray }, { "java/lang/String", "toLowerCase", "()Ljava/lang/String;", str_toLower },
    { "java/lang/String", "valueOf", "(I)Ljava/lang/String;", str_valueOfI },
    { "java/lang/Integer", "parseInt", "(Ljava/lang/String;)I", int_parse },
    { "java/lang/StringBuffer", "<init>", "()V", sb_init },
    { "java/lang/StringBuffer", "append", "(Ljava/lang/String;)Ljava/lang/StringBuffer;", sb_appS },
    { "java/lang/StringBuffer", "append", "(I)Ljava/lang/StringBuffer;", sb_appI },
    { "java/lang/StringBuffer", "append", "(C)Ljava/lang/StringBuffer;", sb_appC },
    { "java/lang/StringBuffer", "capacity", "()I", sb_cap }, { "java/lang/StringBuffer", "delete", "(II)Ljava/lang/StringBuffer;", sb_delete },
    { "java/lang/StringBuffer", "toString", "()Ljava/lang/String;", sb_toString },
    { "java/lang/System", "currentTimeMillis", "()J", sys_time }, { "java/lang/System", "gc", "()V", sys_gc },
    { "java/io/PrintStream", "print", "(Ljava/lang/String;)V", ps_printS }, { "java/io/PrintStream", "println", "(Ljava/lang/String;)V", ps_printlnS },
    { "java/io/PrintStream", "println", "(I)V", ps_printlnI }, { "java/io/PrintStream", "println", "()V", ps_println },
    { "java/lang/Thread", "<init>", "(Ljava/lang/Runnable;)V", th_init }, { "java/lang/Thread", "start", "()V", th_start },
    { "java/lang/Thread", "sleep", "(J)V", th_sleep },
    { "java/util/Random", "<init>", "()V", rnd_init }, { "java/util/Random", "nextInt", "()I", rnd_nextInt },
    { "java/util/Vector", "<init>", "()V", vec_init }, { "java/util/Vector", "addElement", "(Ljava/lang/Object;)V", vec_add },
    { "java/util/Vector", "elementAt", "(I)Ljava/lang/Object;", vec_at }, { "java/util/Vector", "size", "()I", vec_size },
    { "java/util/Date", "<init>", "()V", date_init },
    { "java/io/InputStream", "read", "()I", in_read }, { "java/io/InputStream", "read", "([B)I", in_readArr },
    { "java/io/InputStream", "close", "()V", in_close },
    { "java/io/DataInputStream", "<init>", "(Ljava/io/InputStream;)V", dis_init },
    { "java/io/DataInputStream", "readUnsignedByte", "()I", dis_rub }, { "java/io/DataInputStream", "readFully", "([B)V", dis_readFully },
    { "java/io/InputStreamReader", "<init>", "(Ljava/io/InputStream;)V", dis_init },
    { "java/io/InputStreamReader", "read", "()I", isr_read }, { "java/io/InputStreamReader", "close", "()V", in_close },
    { "java/io/ByteArrayOutputStream", "<init>", "()V", baos_init }, { "java/io/ByteArrayOutputStream", "write", "([BII)V", baos_write },
    { "java/io/ByteArrayOutputStream", "toByteArray", "()[B", baos_toBytes }, { "java/io/ByteArrayOutputStream", "close", "()V", in_close },
    { "javax/microedition/lcdui/Display", "getDisplay", "(Ljavax/microedition/midlet/MIDlet;)Ljavax/microedition/lcdui/Display;", disp_get },
    { "javax/microedition/lcdui/Display", "setCurrent", "(Ljavax/microedition/lcdui/Displayable;)V", disp_setCurrent },
    { "javax/microedition/lcdui/Canvas", "<init>", "()V", canvas_init }, { "javax/microedition/lcdui/Canvas", "repaint", "()V", canvas_repaint },
    { "javax/microedition/lcdui/Canvas", "serviceRepaints", "()V", canvas_service },
    { "javax/microedition/lcdui/Canvas", "setFullScreenMode", "(Z)V", canvas_full },
    { "javax/microedition/lcdui/Font", "getFont", "(III)Ljavax/microedition/lcdui/Font;", font_get },
    { "javax/microedition/lcdui/Font", "getHeight", "()I", font_height }, { "javax/microedition/lcdui/Font", "charsWidth", "([CII)I", font_charsWidth },
    { "javax/microedition/lcdui/Image", "createImage", "(Ljava/lang/String;)Ljavax/microedition/lcdui/Image;", img_create },
    { "javax/microedition/lcdui/Image", "getWidth", "()I", img_w }, { "javax/microedition/lcdui/Image", "getHeight", "()I", img_h },
    { "javax/microedition/lcdui/Graphics", "setColor", "(I)V", g_setColorI }, { "javax/microedition/lcdui/Graphics", "setColor", "(III)V", g_setColor3 },
    { "javax/microedition/lcdui/Graphics", "setClip", "(IIII)V", g_setClip }, { "javax/microedition/lcdui/Graphics", "setFont", "(Ljavax/microedition/lcdui/Font;)V", g_setFont },
    { "javax/microedition/lcdui/Graphics", "fillRect", "(IIII)V", g_fillRect }, { "javax/microedition/lcdui/Graphics", "drawRect", "(IIII)V", g_drawRect },
    { "javax/microedition/lcdui/Graphics", "drawLine", "(IIII)V", g_drawLine },
    { "javax/microedition/lcdui/Graphics", "drawImage", "(Ljavax/microedition/lcdui/Image;III)V", g_drawImage },
    { "javax/microedition/lcdui/Graphics", "drawRegion", "(Ljavax/microedition/lcdui/Image;IIIIIIII)V", g_drawRegion },
    { "javax/microedition/lcdui/Graphics", "drawString", "(Ljava/lang/String;III)V", g_drawString },
    { "javax/microedition/midlet/MIDlet", "<init>", "()V", midlet_init },
    { "javax/microedition/midlet/MIDlet", "notifyDestroyed", "()V", midlet_destroyed },
    { "javax/microedition/midlet/MIDlet", "platformRequest", "(Ljava/lang/String;)Z", midlet_platformReq },
    { "javax/microedition/io/Connector", "open", "(Ljava/lang/String;)Ljavax/microedition/io/Connection;", conn_open },
    { "javax/microedition/io/Connection", "close", "()V", conn_close },
    { "javax/microedition/rms/RecordStore", "openRecordStore", "(Ljava/lang/String;Z)Ljavax/microedition/rms/RecordStore;", rs_open },
    { "javax/microedition/rms/RecordStore", "getRecord", "(I)[B", rs_getRecord },
    { "javax/microedition/rms/RecordStore", "addRecord", "([BII)I", rs_addRecord },
    { "javax/microedition/rms/RecordStore", "closeRecordStore", "()V", rs_close },
    { "javax/microedition/rms/RecordStore", "deleteRecordStore", "(Ljava/lang/String;)V", rs_delete },
    { "javax/wireless/messaging/Message", "setAddress", "(Ljava/lang/String;)V", msg_noop },
    { "javax/wireless/messaging/TextMessage", "setPayloadText", "(Ljava/lang/String;)V", msg_noop },
};

NativeFn midp_native(const char *cls, const char *name, const char *desc) {
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++)
        if (!strcmp(table[i].cls, cls) && !strcmp(table[i].name, name) && !strcmp(table[i].desc, desc)) return table[i].fn;
    return NULL;
}

/* draw UTF-8 text into any ABGR buffer (used by the host for labels and side panels) */
int midp_text(uint32_t *buf, int stride, int bw, int bh, int x, int y, const char *s, uint32_t col, int bold) {
    int sx0 = clipx0, sy0 = clipy0, sx1 = clipx1, sy1 = clipy1;
    int x0 = x;
    const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        uint32_t c = *p++;
        if ((c & 0xE0) == 0xC0 && *p) c = ((c & 31) << 6) | (*p++ & 63);
        else if ((c & 0xF0) == 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        int g = glyph(c);
        if (g >= 0) for (int r = 0; r < MIDP_FONT_ROWS; r++) {
            unsigned bits = (fnt_bits[g * MIDP_FONT_ROWS * 2 + r * 2] << 8) | fnt_bits[g * MIDP_FONT_ROWS * 2 + r * 2 + 1];
            for (int k = 0; k < 16; k++) if (bits & (0x8000u >> k))
                for (int b = 0; b <= bold; b++) {
                    int xx = x + k + b, yy = y + r;
                    if (xx >= 0 && yy >= 0 && xx < bw && yy < bh) buf[yy * stride + xx] = col;
                }
        }
        x += midp_char_width((uint16_t)c, 0);
    }
    clipx0 = sx0; clipy0 = sy0; clipx1 = sx1; clipy1 = sy1;
    return x - x0;
}
int midp_text_width(const char *s) {
    int w = 0; const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        uint32_t c = *p++;
        if ((c & 0xE0) == 0xC0 && *p) c = ((c & 31) << 6) | (*p++ & 63);
        else if ((c & 0xF0) == 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        w += midp_char_width((uint16_t)c, 0);
    }
    return w;
}
