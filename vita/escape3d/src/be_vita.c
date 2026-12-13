/* PS Vita GPU backend.
 *
 * tri.c hands over triangles in eye space, already lit and clipped on the CPU, with the game's
 * projection matrix. This file sends them to the Vita's graphics chip through vitaGL (GXM), using
 * vitaGL's own built-in shaders (the fixed-function pipeline of OpenGL 1.x): glVertexPointer,
 * glTexCoordPointer, glColorPointer, glDrawArrays, and the GL state for texture, fog, blend, depth
 * test, alpha test and scissor. The picture goes to the full 960x544 screen.
 *
 * Custom GLSL shaders are NOT used on purpose. vitaGL compiles GLSL at glLinkProgram through the
 * console compiler (libshacccg), and on this console that step brings the whole app down even for a
 * shader of three lines. The built-in shaders avoid that path and also give fog, alpha test and the
 * texture environment modes for free.
 *
 * The software renderer (host/be_soft.c) stays in the binary: if the GPU cannot start, every call
 * here is passed to it instead, so the game still runs.
 */
#include <vitaGL.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "gles.h"
#include "be_vita.h"

void host_log(const char *fmt, ...);
void tri_assemble(int mode, const Vtx *v, int n);

/* host/be_soft.c, renamed by the build (-Dbe_init=be_soft_init ...) so both backends fit in one binary */
void be_soft_init(int w, int h);
void be_soft_clear(uint32_t mask);
void be_soft_draw(int mode, const Vtx *v, int n);
void be_soft_tex_upload(Tex *t);
void be_soft_tex_free(Tex *t);
void be_soft_frame_begin(void);
void be_soft_frame_end(void);
void be_soft_game_frame(void);
void be_soft_tri(const Vtx *a, const Vtx *b, const Vtx *c);

/* vitashark (the GLSL to GXP part of vitaGL) asks libSceShaccCgExt to patch the shader compiler.
 * That library needs taiHEN, which a normal application does not have, so the patch stays off and
 * the shaders go through the plain compiler of libshacccg. */
int sceShaccCgExtEnableExtensions(void) { return -1; }
void sceShaccCgExtDisableExtensions(void) { }

#define SCR_W 960
#define SCR_H 544
#define MAXV 16384

#ifndef GL_GREATER
#define GL_GREATER 0x0204
#endif
#ifndef GL_ALPHA_TEST
#define GL_ALPHA_TEST 0x0BC0
#endif
#ifndef GL_FOG
#define GL_FOG 0x0B60
#endif
#ifndef GL_TEXTURE_ENV
#define GL_TEXTURE_ENV 0x2300
#endif
#ifndef GL_TEXTURE_ENV_MODE
#define GL_TEXTURE_ENV_MODE 0x2200
#endif
#ifndef GL_VERTEX_ARRAY
#define GL_VERTEX_ARRAY 0x8074
#endif
#ifndef GL_COLOR_ARRAY
#define GL_COLOR_ARRAY 0x8076
#endif
#ifndef GL_TEXTURE_COORD_ARRAY
#define GL_TEXTURE_COORD_ARRAY 0x8078
#endif

static int gpu_active;
int be_vita_active(void) { return gpu_active; }

/* ------------------------------------------------------------------ batch */
typedef struct { float x, y, z, u, v; float r, g, b, a; } GpuV;
typedef struct { GLuint tex; float su, sv; int opaque; } VTex;   /* t->be */

static GpuV batch[MAXV];
static int nb;
static int scissor_on;

static void set_pointers(const GpuV *v) {
    glVertexPointer(3, GL_FLOAT, sizeof(GpuV), (const GLvoid *)&v[0].x);
    glTexCoordPointer(2, GL_FLOAT, sizeof(GpuV), (const GLvoid *)&v[0].u);
    glColorPointer(4, GL_FLOAT, sizeof(GpuV), (const GLvoid *)&v[0].r);
}

static void flush(void) {
    if (!nb) return;
    set_pointers(batch);
    glDrawArrays(GL_TRIANGLES, 0, nb);
    nb = 0;
}

static void set_scissor(int on) {
    if (on) { if (!scissor_on) { glEnable(GL_SCISSOR_TEST); scissor_on = 1; } }
    else if (scissor_on) { glDisable(GL_SCISSOR_TEST); scissor_on = 0; }
}

/* the state of the current draw (gles.c fills gs) */
static void apply_state(void) {
    float m[16];
    memcpy(m, gs.proj, 64);
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(m);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glDisable(GL_CULL_FACE);                       /* tri.c already culled */
    if (gs.depth_test) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask((gs.depth_test && gs.depth_mask) ? GL_TRUE : GL_FALSE);

    if (gs.blend) { glEnable(GL_BLEND); glBlendFunc(gs.blend_src, gs.blend_dst); }
    else glDisable(GL_BLEND);

    if (gs.alpha_test) { glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.0f); }
    else glDisable(GL_ALPHA_TEST);

    if (gs.fog) {
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, gs.fog_mode);
        glFogf(GL_FOG_START, gs.fog_start);
        glFogf(GL_FOG_END, gs.fog_end);
        glFogf(GL_FOG_DENSITY, gs.fog_density);
        glFogfv(GL_FOG_COLOR, gs.fog_color);
    } else glDisable(GL_FOG);

    Tex *t = gs.tex;
    VTex *vt = t ? (VTex *)t->be : NULL;
    if (vt && vt->tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, vt->tex);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, gs.tex_env);
    } else glDisable(GL_TEXTURE_2D);

    if (gs.scissor) {
        int x = gs.sc[0], y = gs.sc[1], w = gs.sc[2], h = gs.sc[3];
        int ytop = 272 - (y + h);                  /* same window as the software renderer */
        if (x < 0) x = 0;
        if (ytop < 0) ytop = 0;
        if (w > 480 - x) w = 480 - x;
        if (h > 272 - ytop) h = 272 - ytop;
        if (w < 0) w = 0;
        if (h < 0) h = 0;
        glScissor(x * 2, (272 - ytop - h) * 2, w * 2, h * 2);
        set_scissor(1);
    } else set_scissor(0);
}

/* ------------------------------------------------------------------ start */
static int file_ok(const char *p) {
    SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
    if (fd < 0) return 0;
    sceIoClose(fd);
    return 1;
}

/* One triangle through the built-in shaders. vitaGL compiles those on the first draw, so this is
 * also the test of the shader compiler: the log line after it only appears when it worked. */
static void test_draw(void) {
    static const float v[9] = { -0.6f, -0.6f, 0.0f, 0.6f, -0.6f, 0.0f, 0.0f, 0.6f, 0.0f };
    static const float c[12] = { 1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1 };
    const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    host_log("GPU: test draw: setting up");
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_FOG);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_SCISSOR_TEST);
    scissor_on = 0;
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(id);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, v);
    glColorPointer(4, GL_FLOAT, 0, c);
    host_log("GPU: test draw: drawing");
    glDrawArrays(GL_TRIANGLES, 0, 3);
    host_log("GPU: test draw: ok");
}

int be_vita_start(void) {
    /* the shader compiler of the console must be there: the built-in shaders go through it too */
    SceIoStat st;
    memset(&st, 0, sizeof st);
    int sr = sceIoGetstat("ur0:data/external/libshacccg.suprx", &st);
    host_log("GPU: libshacccg stat %d, %u bytes", sr, sr >= 0 ? (unsigned)st.st_size : 0u);
    if (!file_ok("ur0:data/external/libshacccg.suprx")) {
        host_log("GPU: ur0:data/external/libshacccg.suprx is missing");
        if (file_ok("ur0:data/libshacccg.suprx"))
            host_log("GPU: ur0:data/libshacccg.suprx is there; move it into ur0:data/external/");
        host_log("GPU: using the software renderer");
        return 0;
    }
    /* vglInit* does NOT return 1 on success: it returns 1 only when the framebuffer had to be
     * shrunk to the panel size, and 0 when all went well. So the return value says nothing about
     * the result. The RAM pool exists only after a good init: use it as the test. */
    host_log("GPU: starting vitaGL");
    vglInit(4 * 1024 * 1024);
    host_log("GPU: vglInit returned");
    size_t ram_free = vglMemFree(VGL_MEM_RAM);
    host_log("GPU: RAM pool %.1f of %.1f MB", ram_free / (1024.0 * 1024.0),
             vglMemTotal(VGL_MEM_RAM) / (1024.0 * 1024.0));
    if (ram_free == 0) {
        host_log("GPU: no RAM pool, using the software renderer");
        return 0;
    }
    gpu_active = 1;                       /* from here on vitaGL owns GXM: no vita2d any more */
    glViewport(0, 0, SCR_W, SCR_H);
    glDisable(GL_CULL_FACE);
    glDepthFunc(GL_LESS);
    glClearDepthf(1.0f);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    host_log("GPU: display ready");
    test_draw();
    vglSwapBuffers(GL_FALSE);
    host_log("GPU: ready, %.1f of %.1f MB free",
             vglMemFree(VGL_MEM_RAM) / (1024.0 * 1024.0), vglMemTotal(VGL_MEM_RAM) / (1024.0 * 1024.0));
    return 1;
}

void be_vita_present(void) { if (gpu_active) vglSwapBuffers(GL_FALSE); }

/* ------------------------------------------------------------------ backend */
void be_init(int w, int h) { if (!gpu_active) be_soft_init(w, h); }

void be_frame_begin(void) {
    if (!gpu_active) { be_soft_frame_begin(); return; }
    nb = 0;
}
void be_frame_end(void) {
    if (!gpu_active) { be_soft_frame_end(); return; }
    flush();
    glFlush();
}
void be_game_frame(void) {
    if (!gpu_active) { be_soft_game_frame(); return; }
    flush();
}

void be_clear(uint32_t mask) {
    if (!gpu_active) { be_soft_clear(mask); return; }
    flush();
    GLbitfield bits = 0;
    if (mask & 0x4000) {
        glClearColor(gs.clear[0], gs.clear[1], gs.clear[2], 1.0f);
        bits |= GL_COLOR_BUFFER_BIT;
    }
    if (mask & 0x100) { glClearDepthf(1.0f); bits |= GL_DEPTH_BUFFER_BIT; }
    if (!bits) return;
    int sc = scissor_on;
    set_scissor(0);
    glClear(bits);
    if (sc) set_scissor(1);
}

void be_draw(int mode, const Vtx *v, int n) {
    if (!gpu_active) { be_soft_draw(mode, v, n); return; }
    flush();
    apply_state();
    tri_assemble(mode, v, n);
    flush();
}

void be_tri(const Vtx *a, const Vtx *b, const Vtx *c) {
    if (!gpu_active) { be_soft_tri(a, b, c); return; }
    if (nb + 3 > MAXV) flush();
    const Vtx *in[3] = { a, b, c };
    for (int i = 0; i < 3; i++) {
        GpuV *o = &batch[nb++];
        o->x = in[i]->x; o->y = in[i]->y; o->z = in[i]->z;
        o->u = in[i]->u; o->v = in[i]->v;
        o->r = in[i]->c[0]; o->g = in[i]->c[1]; o->b = in[i]->c[2]; o->a = in[i]->c[3];
    }
}

/* ------------------------------------------------------------------ textures */
void be_tex_upload(Tex *t) {
    if (!gpu_active) { be_soft_tex_upload(t); return; }
    VTex *vt = (VTex *)t->be;
    if (!vt) { vt = (VTex *)calloc(1, sizeof *vt); if (!vt) return; t->be = vt; }
    if (vt->tex) { glDeleteTextures(1, &vt->tex); vt->tex = 0; }
    if (!t->px || t->w <= 0 || t->h <= 0) return;

    int w = t->w, h = t->h, pw = 1, ph = 1;
    while (pw < w) pw <<= 1;
    while (ph < h) ph <<= 1;
    int opaque = !t->has_alpha;
    const uint32_t *src = t->px;
    uint32_t *pad = NULL;
    if (pw != w || ph != h || opaque) {         /* the chip wants powers of two; no alpha means solid */
        pad = (uint32_t *)malloc((size_t)pw * ph * 4);
        if (!pad) { host_log("GPU: no memory for a %dx%d texture", w, h); return; }
        for (int y = 0; y < ph; y++)
            for (int x = 0; x < pw; x++) {
                uint32_t p = (x < w && y < h) ? src[y * w + x] : 0;
                pad[y * pw + x] = opaque ? (p | 0xFF000000u) : p;
            }
        src = pad;
    }
    glGenTextures(1, &vt->tex);
    glBindTexture(GL_TEXTURE_2D, vt->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, t->min == 0x2600 ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, t->mag == 0x2600 ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, t->wrap_s == 0x2901 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, t->wrap_t == 0x2901 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    free(pad);
    vt->su = (float)w / (float)pw;
    vt->sv = (float)h / (float)ph;
    vt->opaque = opaque;
    /* t->px stays: the game still reads its own pixel buffer */
    t->dirty = 0;
}

void be_tex_free(Tex *t) {
    if (!gpu_active) { be_soft_tex_free(t); return; }
    VTex *vt = (VTex *)t->be;
    if (!vt) return;
    if (vt->tex) glDeleteTextures(1, &vt->tex);
    free(vt);
    t->be = NULL;
}

/* ------------------------------------------------------------------ error screens */
/* A CPU picture (RGBA, top row first) full screen. */
void be_vita_showing(const uint32_t *rgba, int w, int h) {
    if (!gpu_active) return;
    static GLuint tex;
    static int tw, th;
    int pw = 1, ph = 1;
    while (pw < w) pw <<= 1;
    while (ph < h) ph <<= 1;
    uint32_t *pad = (uint32_t *)malloc((size_t)pw * ph * 4);
    if (!pad) return;
    for (int y = 0; y < ph; y++)
        for (int x = 0; x < pw; x++)
            pad[y * pw + x] = (x < w && y < h) ? (rgba[y * w + x] | 0xFF000000u) : 0xFF000000u;
    if (!tex || tw != pw || th != ph) {
        if (tex) glDeleteTextures(1, &tex);
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, pad);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        tw = pw; th = ph;
    } else {
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, pad);
    }
    free(pad);

    const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_FOG);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, 0x1E01);   /* replace */
    set_scissor(0);
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(id);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    static GpuV quad[6];
    const float xs[4] = { -1, 1, 1, -1 }, ys[4] = { -1, -1, 1, 1 }, us[4] = { 0, 1, 1, 0 }, vs[4] = { 1, 1, 0, 0 };
    const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) {
        int k = idx[i];
        quad[i].x = xs[k]; quad[i].y = ys[k]; quad[i].z = 0;
        quad[i].u = us[k] * ((float)w / pw); quad[i].v = vs[k] * ((float)h / ph);
        quad[i].r = quad[i].g = quad[i].b = quad[i].a = 1.0f;
    }
    set_pointers(quad);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}
