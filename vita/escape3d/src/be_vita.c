/* PS Vita GPU backend.
 *
 * tri.c hands over triangles in eye space, already lit and clipped on the CPU, with the game's
 * projection matrix. This file sends them to the Vita's graphics chip through vitaGL (GXM) with one
 * small shader: position = projection * vertex, then one texture with the game's blend mode, depth
 * test, fog, alpha test and scissor.  The picture goes to the full 960x544 screen.
 *
 * The software renderer (host/be_soft.c) stays in the binary: if the GPU or the shader cannot start,
 * every call here is passed to it instead, so the game still runs.
 *
 * vitaGL compiles the shaders at run time and needs the shader compiler of the console:
 * ur0:data/external/libshacccg.suprx. Without that file the GPU path is skipped.
 */
#include <vitaGL.h>
#include <psp2/io/fcntl.h>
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

static int gpu_active;
int be_vita_active(void) { return gpu_active; }

/* ------------------------------------------------------------------ shaders */
static const char vs_src[] =
    "attribute highp vec3 aPos;\n"
    "attribute highp vec2 aUV;\n"
    "attribute highp vec4 aCol;\n"
    "uniform highp mat4 uProj;\n"
    "varying highp vec2 vUV;\n"
    "varying highp vec4 vCol;\n"
    "varying highp float vEye;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos, 1.0);\n"
    "  vUV = aUV;\n"
    "  vCol = aCol;\n"
    "  vEye = -aPos.z;\n"
    "}\n";

static const char fs_src[] =
    "precision highp float;\n"
    "uniform sampler2D uTex;\n"
    "uniform int uUseTex;\n"
    "uniform int uTexEnv;\n"
    "uniform int uOpaque;\n"
    "uniform vec2 uUVScale;\n"
    "uniform int uAlphaTest;\n"
    "uniform int uFogMode;\n"
    "uniform float uFogStart;\n"
    "uniform float uFogEnd;\n"
    "uniform float uFogDensity;\n"
    "uniform vec3 uFogColor;\n"
    "varying vec2 vUV;\n"
    "varying vec4 vCol;\n"
    "varying float vEye;\n"
    "void main() {\n"
    "  vec4 c = vCol;\n"
    "  if (uUseTex == 1) {\n"
    "    vec4 t = texture2D(uTex, vUV * uUVScale);\n"
    "    if (uOpaque == 1) t.a = 1.0;\n"
    "    if (uTexEnv == 1) c = t;\n"
    "    else if (uTexEnv == 2) c = vec4(mix(c.rgb, t.rgb, t.a), c.a);\n"
    "    else if (uTexEnv == 3) c = vec4(min(c.rgb + t.rgb, vec3(1.0)), c.a * t.a);\n"
    "    else c = vec4(c.rgb * t.rgb, c.a * t.a);\n"
    "  }\n"
    "  if (uAlphaTest == 1 && c.a <= 0.0) discard;\n"
    "  if (uFogMode == 1) c.rgb = mix(uFogColor, c.rgb, clamp((uFogEnd - vEye) / (uFogEnd - uFogStart), 0.0, 1.0));\n"
    "  else if (uFogMode == 2) { float d = uFogDensity * vEye; c.rgb = mix(uFogColor, c.rgb, clamp(exp(-d * d), 0.0, 1.0)); }\n"
    "  else if (uFogMode == 3) c.rgb = mix(uFogColor, c.rgb, clamp(exp(-uFogDensity * vEye), 0.0, 1.0));\n"
    "  gl_FragColor = c;\n"
    "}\n";

/* ------------------------------------------------------------------ state */
typedef struct { float x, y, z, u, v; unsigned char r, g, b, a; } GpuV;
typedef struct { GLuint tex; float su, sv; int opaque; } VTex;   /* t->be */

static GpuV batch[MAXV];
static int nb;
static GLuint prog, vbo;
static GLint uProj, uTex, uUseTex, uTexEnv, uOpaque, uUVScale, uAlphaTest;
static GLint uFogMode, uFogStart, uFogEnd, uFogDensity, uFogColor;
static int scissor_on;

static void flush(void) {
    if (!nb) return;
    if (!prog) { nb = 0; return; }
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nb * (GLsizeiptr)sizeof(GpuV), batch, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuV), (const GLvoid *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GpuV), (const GLvoid *)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GpuV), (const GLvoid *)20);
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
    glUniformMatrix4fv(uProj, 1, GL_FALSE, m);

    glDisable(GL_CULL_FACE);                       /* tri.c already culled */
    if (gs.depth_test) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask((gs.depth_test && gs.depth_mask) ? GL_TRUE : GL_FALSE);

    if (gs.blend) { glEnable(GL_BLEND); glBlendFunc(gs.blend_src, gs.blend_dst); }
    else glDisable(GL_BLEND);

    glUniform1i(uAlphaTest, gs.alpha_test ? 1 : 0);

    if (gs.fog) {
        int mode = gs.fog_mode == 0x2601 ? 1 : gs.fog_mode == 0x801 ? 2 : 3;
        float start = gs.fog_start, end = gs.fog_end;
        if (mode != 1) { start = 0; end = gs.fog_density > 0 ? 3.0f / gs.fog_density : 1000; }
        if (end <= start) end = start + 0.001f;
        glUniform1i(uFogMode, mode);
        glUniform1f(uFogStart, start);
        glUniform1f(uFogEnd, end);
        glUniform1f(uFogDensity, gs.fog_density);
        glUniform3f(uFogColor, gs.fog_color[0], gs.fog_color[1], gs.fog_color[2]);
    } else glUniform1i(uFogMode, 0);

    Tex *t = gs.tex;
    VTex *vt = t ? (VTex *)t->be : NULL;
    int use = vt && vt->tex ? 1 : 0;
    glUniform1i(uUseTex, use);
    if (use) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, vt->tex);
        glUniform1i(uTex, 0);
        glUniform2f(uUVScale, vt->su, vt->sv);
        glUniform1i(uOpaque, vt->opaque);
        glUniform1i(uTexEnv, gs.tex_env == 0x1E01 ? 1 : gs.tex_env == 0x2101 ? 2 : gs.tex_env == 0x0104 ? 3 : 0);
    }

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

static GLuint make_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char txt[512];
        GLsizei n = 0;
        txt[0] = 0;
        glGetShaderInfoLog(s, sizeof txt - 1, &n, txt);
        if (n > 0) txt[n] = 0;
        host_log("GPU: shader: %s", txt);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static int make_program(void) {
    GLuint vs = make_shader(GL_VERTEX_SHADER, vs_src);
    if (!vs) return 0;
    GLuint fs = make_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!fs) { glDeleteShader(vs); return 0; }
    prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUV");
    glBindAttribLocation(prog, 2, "aCol");
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char txt[512];
        GLsizei n = 0;
        txt[0] = 0;
        glGetProgramInfoLog(prog, sizeof txt - 1, &n, txt);
        if (n > 0) txt[n] = 0;
        host_log("GPU: link: %s", txt);
        glDeleteProgram(prog);
        prog = 0;
        return 0;
    }
    glUseProgram(prog);
    uProj = glGetUniformLocation(prog, "uProj");
    uTex = glGetUniformLocation(prog, "uTex");
    uUseTex = glGetUniformLocation(prog, "uUseTex");
    uTexEnv = glGetUniformLocation(prog, "uTexEnv");
    uOpaque = glGetUniformLocation(prog, "uOpaque");
    uUVScale = glGetUniformLocation(prog, "uUVScale");
    uAlphaTest = glGetUniformLocation(prog, "uAlphaTest");
    uFogMode = glGetUniformLocation(prog, "uFogMode");
    uFogStart = glGetUniformLocation(prog, "uFogStart");
    uFogEnd = glGetUniformLocation(prog, "uFogEnd");
    uFogDensity = glGetUniformLocation(prog, "uFogDensity");
    uFogColor = glGetUniformLocation(prog, "uFogColor");
    glGenBuffers(1, &vbo);
    return 1;
}

int be_vita_start(void) {
    if (!file_ok("ur0:data/external/libshacccg.suprx")) {
        host_log("GPU: ur0:data/external/libshacccg.suprx is missing");
        if (file_ok("ur0:data/libshacccg.suprx"))
            host_log("GPU: ur0:data/libshacccg.suprx is there; move it into ur0:data/external/");
        host_log("GPU: using the software renderer");
        return 0;
    }
    if (!vglInit(4 * 1024 * 1024)) {
        host_log("GPU: vglInit failed, using the software renderer");
        return 0;
    }
    gpu_active = 1;                       /* from here on vitaGL owns GXM: no vita2d any more */
    glViewport(0, 0, SCR_W, SCR_H);
    glDisable(GL_CULL_FACE);
    glDepthFunc(GL_LESS);
    glClearDepthf(1.0f);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!make_program()) { host_log("GPU: the shader did not build, the screen stays black"); return 1; }
    host_log("GPU: ready, %.1f MB free", vglMemFree(VGL_MEM_RAM) / (1024.0 * 1024.0));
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
        o->r = (unsigned char)(in[i]->c[0] * 255.0f + 0.5f);
        o->g = (unsigned char)(in[i]->c[1] * 255.0f + 0.5f);
        o->b = (unsigned char)(in[i]->c[2] * 255.0f + 0.5f);
        o->a = (unsigned char)(in[i]->c[3] * 255.0f + 0.5f);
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
    free(t->px);                     /* the chip has the picture now */
    t->px = NULL;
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
void be_vita_showing(const uint32_t *rgba, int w, int h) {
    if (!gpu_active || !prog) return;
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

    float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    glUniformMatrix4fv(uProj, 1, GL_FALSE, id);
    glUniform1i(uUseTex, 1);
    glUniform1i(uTexEnv, 0);
    glUniform1i(uOpaque, 1);
    glUniform2f(uUVScale, (float)w / pw, (float)h / ph);
    glUniform1i(uAlphaTest, 0);
    glUniform1i(uFogMode, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    set_scissor(0);

    nb = 0;
    float u1 = 1.0f, v1 = 1.0f;
    float xs[4] = { -1, 1, 1, -1 }, ys[4] = { -1, -1, 1, 1 }, us[4] = { 0, u1, u1, 0 }, vs[4] = { 1, 1, 0, 0 };
    int idx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) {
        int k = idx[i];
        GpuV *o = &batch[nb++];
        o->x = xs[k]; o->y = ys[k]; o->z = 0;
        o->u = us[k]; o->v = vs[k];
        o->r = o->g = o->b = o->a = 255;
    }
    flush();
}
