/* PSP backend: triangles (eye space, already lit and near-clipped on the CPU) go to the graphics chip
 * with the game's projection, turned 90 degrees so the portrait game fills the screen of a PSP held
 * on its side. */
#include "gles.h"
#include <pspgu.h>
#include <pspkernel.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>

void tri_assemble(int mode, const Vtx *v, int n);

#define DLIST_SIZE (1024 * 1024)
static unsigned int *dlist;
int gu_rotate = 1;                       /* 1: portrait game on a PSP held sideways */
static float view_scale_x = 1, view_scale_y = 1;
static int lw, lh;                       /* logical (portrait) size the game renders at */

typedef struct { float u, v; uint32_t c; float x, y, z; } GuV;
typedef struct { void *px; int w, h, psm; } GuTex;
static void *dead_px[512]; static int ndead_px;
static void free_later(void *p) { if (!p) return; if (ndead_px < 512) dead_px[ndead_px++] = p; else free(p); }
static GuV *batch; static int nb, cap_b;
static void flush(void);

void be_init(int w, int h) {
    lw = w; lh = h;
    dlist = (unsigned int *)memalign(64, DLIST_SIZE);
}

/* logical w x h (portrait) scaled to fit the 480x272 screen turned on its side, keeping the shape */
void be_set_view(float sx, float sy) { view_scale_x = sx; view_scale_y = sy; }

void be_frame_begin(void) {
    sceGuStart(GU_DIRECT, dlist);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_LIGHTING);
    sceGuDepthRange(65535, 0);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    ScePspFMatrix4 id; memset(&id, 0, sizeof id); id.x.x = id.y.y = id.z.z = id.w.w = 1;
    sceGuSetMatrix(GU_VIEW, &id);
    sceGuSetMatrix(GU_MODEL, &id);
    nb = 0;
}
void be_frame_end(void) {
    flush();
    sceGuFinish();
    sceGuSync(0, 0);
    for (int i = 0; i < ndead_px; i++) free(dead_px[i]);
    ndead_px = 0;
}

/* While the game shows a menu it stops drawing: keep a copy of its last picture in spare video memory
 * and put it back each frame, so the two screen buffers don't alternate between old pictures. */
uint32_t be_draw_offset;                                /* which buffer we draw into (set after each swap) */
static int game_drew;
#define SNAP_OFFSET (2 * 512 * 272 * 4 + 512 * 272 * 2)
void be_game_frame(void) {
    flush();
    void *vram = (void *)0x04000000;
    if (game_drew) sceGuCopyImage(GU_PSM_8888, 0, 0, 480, 272, 512, (char *)vram + be_draw_offset, 0, 0, 512, (char *)vram + SNAP_OFFSET);
    else sceGuCopyImage(GU_PSM_8888, 0, 0, 480, 272, 512, (char *)vram + SNAP_OFFSET, 0, 0, 512, (char *)vram + be_draw_offset);
    sceGuTexSync();
    game_drew = 0;
}
void be_clear(uint32_t mask) {
    game_drew = 1;
    flush();
    int f = 0;
    if (mask & 0x4000) {
        f |= GU_COLOR_BUFFER_BIT;
        sceGuClearColor((uint32_t)(gs.clear[0] * 255) | (uint32_t)(gs.clear[1] * 255) << 8 | (uint32_t)(gs.clear[2] * 255) << 16 | 0xFF000000u);
    }
    if (mask & 0x100) { f |= GU_DEPTH_BUFFER_BIT; sceGuClearDepth(0); }
    if (f) {
        sceGuDisable(GU_SCISSOR_TEST);
        sceGuClear(f | GU_FAST_CLEAR_BIT);
        sceGuEnable(GU_SCISSOR_TEST);
    }
}

/* ---------------------------------------------------------------- textures */
/* textures in full colour; when memory runs short, in 16 bits where the picture allows it
 * (5650 without transparency, 5551 with on/off transparency) */
void be_tex_upload(Tex *t) {
    GuTex *g = (GuTex *)t->be;
    if (!g) { g = (GuTex *)calloc(1, sizeof *g); t->be = g; }
    free_later(g->px); g->px = NULL;
    if (!t->px) return;
    int w = t->w, h = t->h, shift = 0;
    while ((w >> shift) > 512 || (h >> shift) > 512) shift++;
    g->w = w >> shift; g->h = h >> shift;
    int gw = g->w < 8 ? 8 : g->w;              /* buffer width: at least 8 pixels */
    int soft = 0, holes = 0;
    if (t->has_alpha) for (int i = 0; i < w * h; i++) { unsigned a = t->px[i] >> 24; if (a != 255) { if (a) soft = 1; else holes = 1; } }
    g->psm = GU_PSM_8888;
    g->px = memalign(16, (size_t)gw * g->h * 4);
    if (!g->px && !soft) { g->psm = holes ? GU_PSM_5551 : GU_PSM_5650; g->px = memalign(16, (size_t)gw * g->h * 2); }
    int bpp = g->psm == GU_PSM_8888 ? 4 : 2;
    if (!g->px) { extern void host_log(const char *, ...); host_log("no memory for a %dx%d texture", g->w, g->h); free(t->px); t->px = NULL; return; }
    for (int y = 0; y < g->h; y++) for (int x = 0; x < gw; x++) {
        int sx = ((x < g->w ? x : g->w - 1) << shift) % w, sy = y << shift;
        uint32_t p = t->px[sy * w + sx];
        if (bpp == 4) ((uint32_t *)g->px)[y * gw + x] = p;
        else {
            unsigned r = p & 255, gg = (p >> 8) & 255, b = (p >> 16) & 255, a = p >> 24;
            ((uint16_t *)g->px)[y * gw + x] = g->psm == GU_PSM_5650 ? (uint16_t)((r >> 3) | (gg >> 2) << 5 | (b >> 3) << 11)
                                                                   : (uint16_t)((r >> 3) | (gg >> 3) << 5 | (b >> 3) << 10 | (a >= 128) << 15);
        }
    }
    g->w = gw;
    sceKernelDcacheWritebackRange(g->px, gw * g->h * bpp);
    /* the CPU copy is not needed any more on the PSP */
    free(t->px); t->px = NULL;
    t->dirty = 0;
}
/* the graphics chip may still read a texture drawn this frame: free it after the frame */
void be_tex_free(Tex *t) {
    GuTex *g = (GuTex *)t->be;
    if (!g) return;
    t->be = NULL;
    free_later(g->px); free(g);
}

/* ---------------------------------------------------------------- state and drawing */
static int blend_factor(uint32_t f, int src, unsigned *fix) {
    switch (f) {
    case 0: *fix = 0; return GU_FIX;
    case 1: *fix = 0xFFFFFF; return GU_FIX;
    case 0x300: return GU_SRC_COLOR;
    case 0x301: return GU_ONE_MINUS_SRC_COLOR;
    case 0x302: return GU_SRC_ALPHA;
    case 0x303: return GU_ONE_MINUS_SRC_ALPHA;
    case 0x304: return GU_DST_ALPHA;
    case 0x305: return GU_ONE_MINUS_DST_ALPHA;
    case 0x306: return src ? GU_DST_COLOR : GU_SRC_COLOR;
    case 0x307: return src ? GU_ONE_MINUS_DST_COLOR : GU_ONE_MINUS_SRC_COLOR;
    }
    *fix = 0xFFFFFF; return GU_FIX;
}

static float cur_proj[16]; static Tex *cur_tex; static int state_set;
static void apply_state(void) {
    /* projection, turned for the sideways screen: x' = y, y' = -x (scaled to keep the shape) */
    ScePspFMatrix4 p; float m[16];
    memcpy(m, gs.proj, 64);
    for (int c = 0; c < 4; c++) {
        float x = m[c * 4 + 0], y = m[c * 4 + 1];
        if (gu_rotate) { m[c * 4 + 0] = y * view_scale_x; m[c * 4 + 1] = -x * view_scale_y; }
        else { m[c * 4 + 0] = x * view_scale_x; m[c * 4 + 1] = y * view_scale_y; }
    }
    memcpy(&p, m, 64);
    sceGuSetMatrix(GU_PROJECTION, &p);
    if (gs.depth_test) sceGuEnable(GU_DEPTH_TEST); else sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(gs.depth_test && gs.depth_mask ? GU_FALSE : GU_TRUE);
    if (gs.blend) {
        unsigned fa = 0, fb = 0;
        int s = blend_factor(gs.blend_src, 1, &fa), d = blend_factor(gs.blend_dst, 0, &fb);
        sceGuEnable(GU_BLEND); sceGuBlendFunc(GU_ADD, s, d, fa, fb);
    } else sceGuDisable(GU_BLEND);
    if (gs.fog) {
        float n = gs.fog_start, f = gs.fog_end;
        if (gs.fog_mode != 0x2601) { n = 0; f = gs.fog_density > 0 ? 3.0f / gs.fog_density : 1000; }
        if (f <= n) f = n + 0.001f;
        sceGuFog(n, f, (uint32_t)(gs.fog_color[0] * 255) | (uint32_t)(gs.fog_color[1] * 255) << 8 | (uint32_t)(gs.fog_color[2] * 255) << 16);
        sceGuEnable(GU_FOG);
    } else sceGuDisable(GU_FOG);
    Tex *t = gs.tex; GuTex *g = t ? (GuTex *)t->be : NULL;
    if (g && g->px) {
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(g->psm, 0, 0, 0);
        sceGuTexImage(0, g->w, g->h, g->w, g->px);
        int fn = gs.tex_env == 0x1E01 ? GU_TFX_REPLACE : gs.tex_env == 0x2101 ? GU_TFX_DECAL : gs.tex_env == 0x0104 ? GU_TFX_ADD : GU_TFX_MODULATE;
        sceGuTexFunc(fn, GU_TCC_RGBA);
        sceGuTexFilter(t->min == 0x2600 ? GU_NEAREST : GU_LINEAR, t->mag == 0x2600 ? GU_NEAREST : GU_LINEAR);
        sceGuTexWrap(t->wrap_s == 0x2901 ? GU_REPEAT : GU_CLAMP, t->wrap_t == 0x2901 ? GU_REPEAT : GU_CLAMP);
        sceGuTexScale(1, 1); sceGuTexOffset(0, 0);
        sceGuTexFlush();
    } else sceGuDisable(GU_TEXTURE_2D);
    if (gs.scissor) {
        /* glScissor is in the game's window pixels (origin bottom left): turn it like the picture */
        extern int app_w, app_h;
        float sx = (float)gs.sc[0] / app_w, sy = (float)gs.sc[1] / app_h, sw = (float)gs.sc[2] / app_w, sh = (float)gs.sc[3] / app_h;
        int x0, y0, x1, y1;
        if (gu_rotate) {
            float W = 480 * view_scale_x, H = 272 * view_scale_y, ox = (480 - W) / 2, oy = (272 - H) / 2;
            x0 = (int)(ox + sy * W); x1 = (int)(ox + (sy + sh) * W); y0 = (int)(oy + sx * H); y1 = (int)(oy + (sx + sw) * H);
        } else {
            float W = 480 * view_scale_x, H = 272 * view_scale_y, ox = (480 - W) / 2, oy = (272 - H) / 2;
            x0 = (int)(ox + sx * W); x1 = (int)(ox + (sx + sw) * W); y0 = (int)(oy + (1 - sy - sh) * H); y1 = (int)(oy + (1 - sy) * H);
        }
        sceGuScissor(x0, y0, x1, y1);
    } else sceGuScissor(0, 0, 480, 272);
}

static void flush(void) {
    if (!nb) return;
    GuV *v = (GuV *)sceGuGetMemory(nb * sizeof(GuV));
    memcpy(v, batch, nb * sizeof(GuV));
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, nb, 0, v);
    nb = 0;
}

static uint32_t pack(const float *c) {
    return (uint32_t)(c[0] * 255 + 0.5f) | (uint32_t)(c[1] * 255 + 0.5f) << 8 | (uint32_t)(c[2] * 255 + 0.5f) << 16 | (uint32_t)(c[3] * 255 + 0.5f) << 24;
}
void be_tri(const Vtx *a, const Vtx *b, const Vtx *c) {
    if (nb + 3 > cap_b) { cap_b = cap_b ? cap_b * 2 : 4096; batch = (GuV *)realloc(batch, cap_b * sizeof(GuV)); }
    const Vtx *in[3] = { a, b, c };
    for (int i = 0; i < 3; i++) {
        GuV *o = &batch[nb++];
        o->u = in[i]->u; o->v = in[i]->v; o->c = pack(in[i]->c);
        o->x = in[i]->x; o->y = in[i]->y; o->z = in[i]->z;
    }
}
void be_draw(int mode, const Vtx *v, int n) {
    flush();
    apply_state();
    tri_assemble(mode, v, n);
    flush();
}
