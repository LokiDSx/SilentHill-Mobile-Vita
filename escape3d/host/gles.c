/* OpenGL ES 1.x for the recompiled game: state, matrices, vertex arrays and lighting on the CPU;
 * triangles go to a small backend (be_*) in eye space with the projection matrix: the PSP's graphics
 * chip on the PSP, a software rasterizer on the PC test build. */
#include "host.h"
#include "gles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define FX(x) ((float)(int32_t)(x) / 65536.0f)

typedef struct { float m[16]; } Mat;          /* column-major, like GL */
static Mat stk[3][32]; static int sp_[3]; static int mmode;
#define CUR (&stk[mmode][sp_[mmode]])

typedef struct { int size, type, stride; uint32_t ptr; int on; } Arr;
static Arr va, ca, na, ta;
static float cur_col[4] = { 1, 1, 1, 1 }, cur_nrm[3] = { 0, 0, 1 };
GlState gs;

static Tex *texs; static int ntex, ctex;
Tex *gl_tex(int id) { return id > 0 && id < ntex ? &texs[id] : NULL; }

static void mat_ident(Mat *m) { memset(m, 0, sizeof *m); m->m[0] = m->m[5] = m->m[10] = m->m[15] = 1; }
static void mat_mul(Mat *r, const Mat *a, const Mat *b) {
    Mat t;
    for (int c = 0; c < 4; c++) for (int rr = 0; rr < 4; rr++) {
        float s = 0; for (int k = 0; k < 4; k++) s += a->m[k * 4 + rr] * b->m[c * 4 + k];
        t.m[c * 4 + rr] = s;
    }
    *r = t;
}
static void mult(const float *m) { Mat b; memcpy(b.m, m, 64); mat_mul(CUR, CUR, &b); }

void gles_init(int w, int h) {
    for (int i = 0; i < 3; i++) { sp_[i] = 0; mat_ident(&stk[i][0]); }
    mmode = 0;
    memset(&gs, 0, sizeof gs);
    gs.vp_w = w; gs.vp_h = h;
    gs.blend_src = 1; gs.blend_dst = 0; gs.depth_mask = 1; gs.cull_face = 0x405; gs.front_face = 0x901;
    gs.fog_mode = 0x800; gs.fog_end = 1; gs.fog_density = 1; gs.tex_env = 0x2100;
    gs.model_amb[0] = gs.model_amb[1] = gs.model_amb[2] = 0.2f; gs.model_amb[3] = 1;
    float ma[4] = { 0.2f, 0.2f, 0.2f, 1 }, md[4] = { 0.8f, 0.8f, 0.8f, 1 }, z4[4] = { 0, 0, 0, 1 };
    memcpy(gs.mat_amb, ma, 16); memcpy(gs.mat_dif, md, 16); memcpy(gs.mat_spe, z4, 16); memcpy(gs.mat_emi, z4, 16);
    for (int i = 0; i < 8; i++) {
        Light *l = &gs.light[i]; memset(l, 0, sizeof *l);
        l->amb[3] = 1; l->dif[3] = 1; l->spe[3] = 1;
        if (i == 0) { l->dif[0] = l->dif[1] = l->dif[2] = 1; l->spe[0] = l->spe[1] = l->spe[2] = 1; }
        l->pos[2] = 1; l->spot_dir[2] = -1; l->spot_cut = 180; l->att[0] = 1;
    }
    if (!texs) { ntex = 1; texs = (Tex *)calloc(1, sizeof(Tex)); }
}

/* ---------------------------------------------------------------- vertex processing */
static float fetch(const Arr *a, uint32_t i, int c) {
    int sz = a->type == 0x1400 || a->type == 0x1401 ? 1 : a->type == 0x1402 || a->type == 0x1403 ? 2 : 4;
    int stride = a->stride ? a->stride : sz * a->size;
    uint32_t p = a->ptr + i * (uint32_t)stride + (uint32_t)(c * sz);
    switch (a->type) {
    case 0x1400: return (float)(int8_t)LD8(p);
    case 0x1401: return (float)LD8(p);
    case 0x1402: return (float)(int16_t)LD16(p);
    case 0x1403: return (float)LD16(p);
    case 0x1406: return u2f(LD32(p));
    case 0x140C: return FX(LD32(p));
    }
    return 0;
}

static void xform(const Mat *m, const float *v, float *o) {   /* v: x y z w */
    for (int r = 0; r < 4; r++) o[r] = m->m[r] * v[0] + m->m[4 + r] * v[1] + m->m[8 + r] * v[2] + m->m[12 + r] * v[3];
}

static void light_vertex(const float *e, const float *nrm, float *col, const float *vcol) {
    const float *amb = gs.color_material ? vcol : gs.mat_amb, *dif = gs.color_material ? vcol : gs.mat_dif;
    float c[3];
    for (int k = 0; k < 3; k++) c[k] = gs.mat_emi[k] + amb[k] * gs.model_amb[k];
    for (int i = 0; i < 8; i++) {
        if (!gs.light_on[i]) continue;
        const Light *l = &gs.light[i];
        float L[3], att = 1;
        if (l->pos[3] != 0) {
            for (int k = 0; k < 3; k++) L[k] = l->pos[k] - e[k];
            float d = sqrtf(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]); if (d > 0) for (int k = 0; k < 3; k++) L[k] /= d;
            float q = l->att[0] + l->att[1] * d + l->att[2] * d * d; att = q > 0 ? 1 / q : 1;
            if (l->spot_cut < 180) {
                float sd = -(L[0] * l->spot_dir[0] + L[1] * l->spot_dir[1] + L[2] * l->spot_dir[2]);
                float sl = sqrtf(l->spot_dir[0] * l->spot_dir[0] + l->spot_dir[1] * l->spot_dir[1] + l->spot_dir[2] * l->spot_dir[2]);
                if (sl > 0) sd /= sl;
                if (sd < cosf(l->spot_cut * 3.14159265f / 180)) att = 0; else att *= powf(sd, l->spot_exp);
            }
        } else {
            float d = sqrtf(l->pos[0] * l->pos[0] + l->pos[1] * l->pos[1] + l->pos[2] * l->pos[2]);
            for (int k = 0; k < 3; k++) L[k] = d > 0 ? l->pos[k] / d : 0;
        }
        if (att <= 0) continue;
        float nd = nrm[0] * L[0] + nrm[1] * L[1] + nrm[2] * L[2]; if (nd < 0) nd = 0;
        float sp = 0;
        if (nd > 0 && (gs.mat_spe[0] > 0 || gs.mat_spe[1] > 0 || gs.mat_spe[2] > 0)) {
            float H[3] = { L[0], L[1], L[2] + 1 };
            float hl = sqrtf(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
            float nh = hl > 0 ? (nrm[0] * H[0] + nrm[1] * H[1] + nrm[2] * H[2]) / hl : 0;
            if (nh > 0) sp = gs.shininess > 0 ? powf(nh, gs.shininess) : 1;
        }
        for (int k = 0; k < 3; k++) c[k] += att * (l->amb[k] * amb[k] + nd * l->dif[k] * dif[k] + sp * l->spe[k] * gs.mat_spe[k]);
    }
    for (int k = 0; k < 3; k++) col[k] = c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k];
    col[3] = dif[3] < 0 ? 0 : dif[3] > 1 ? 1 : dif[3];
}

#define MAXV 8192
static Vtx vbuf[MAXV];

static int process(uint32_t idx, Vtx *o) {
    float v[4] = { 0, 0, 0, 1 };
    for (int c = 0; c < va.size && c < 4; c++) v[c] = fetch(&va, idx, c);
    float e[4]; xform(&stk[0][sp_[0]], v, e);
    if (e[3] != 0 && e[3] != 1) { e[0] /= e[3]; e[1] /= e[3]; e[2] /= e[3]; }
    o->x = e[0]; o->y = e[1]; o->z = e[2];
    float col[4];
    if (ca.on) { for (int c = 0; c < 4; c++) col[c] = c < ca.size ? fetch(&ca, idx, c) : 1; if (ca.type == 0x1401) for (int c = 0; c < 4; c++) if (c < ca.size) col[c] /= 255.0f; }
    else memcpy(col, cur_col, 16);
    if (gs.lighting) {
        float n[3];
        if (na.on) for (int c = 0; c < 3; c++) n[c] = fetch(&na, idx, c); else memcpy(n, cur_nrm, 12);
        if (na.on && na.type == 0x1400) for (int c = 0; c < 3; c++) n[c] /= 127.0f;
        if (na.on && na.type == 0x1402) for (int c = 0; c < 3; c++) n[c] /= 32767.0f;
        const Mat *m = &stk[0][sp_[0]];      /* normals: upper 3x3 of the modelview (no scaling in this game) */
        float en[3] = { m->m[0] * n[0] + m->m[4] * n[1] + m->m[8] * n[2], m->m[1] * n[0] + m->m[5] * n[1] + m->m[9] * n[2],
                        m->m[2] * n[0] + m->m[6] * n[1] + m->m[10] * n[2] };
        float l = sqrtf(en[0] * en[0] + en[1] * en[1] + en[2] * en[2]); if (l > 0) for (int c = 0; c < 3; c++) en[c] /= l;
        light_vertex(e, en, col, col);
    }
    for (int c = 0; c < 4; c++) { float x = col[c] < 0 ? 0 : col[c] > 1 ? 1 : col[c]; o->c[c] = x; }
    if (ta.on) {
        float t[4] = { fetch(&ta, idx, 0), ta.size > 1 ? fetch(&ta, idx, 1) : 0, 0, 1 };
        if (sp_[2]) { float r[4]; xform(&stk[2][sp_[2]], t, r); t[0] = r[0]; t[1] = r[1]; }
        else if (stk[2][0].m[0] != 1 || stk[2][0].m[5] != 1 || stk[2][0].m[12] != 0 || stk[2][0].m[13] != 0) { float r[4]; xform(&stk[2][0], t, r); t[0] = r[0]; t[1] = r[1]; }
        o->u = t[0]; o->v = t[1];
    } else o->u = o->v = 0;
    return 1;
}

/* Landscape: the game was made for a portrait phone screen (320 x 533 for its 2D layer).
 * The 3D view gets a wider projection; each 2D picture is scaled and kept against the screen edge it
 * was near (HUD corners stay in the corners, text stays in the middle, full-screen layers stretch). */
int gl_landscape = 1;
float gl_hud_scale = 0.75f, gl_proj_sx = 0.62f, gl_proj_sy = 1.64f;
static void landscape_fix(int n) {
    float *m = gs.proj;
    int flat = 1;   /* HUD pieces drawn in 3D sit on the near plane (eye z = -0.1) */
    if (m[11] != 0) for (int i = 0; i < n; i++) if (vbuf[i].z < -0.11f || vbuf[i].z > -0.09f) { flat = 0; break; }
    if (m[11] != 0 && !flat) {                          /* the 3D scene */
        for (int c = 0; c < 4; c++) { m[c * 4 + 0] *= gl_proj_sx; m[c * 4 + 1] *= gl_proj_sy; }
        return;
    }
    float sx[MAXV], sy[MAXV], sz[MAXV], x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < n; i++) {
        float cw = m[3] * vbuf[i].x + m[7] * vbuf[i].y + m[11] * vbuf[i].z + m[15]; if (cw == 0) cw = 1;
        float cx = (m[0] * vbuf[i].x + m[4] * vbuf[i].y + m[8] * vbuf[i].z + m[12]) / cw;
        float cy = (m[1] * vbuf[i].x + m[5] * vbuf[i].y + m[9] * vbuf[i].z + m[13]) / cw;
        sz[i] = (m[2] * vbuf[i].x + m[6] * vbuf[i].y + m[10] * vbuf[i].z + m[14]) / cw;
        sx[i] = (cx + 1) * 160; sy[i] = (1 - cy) * 266.5f;
        if (sx[i] < x0) x0 = sx[i]; if (sx[i] > x1) x1 = sx[i]; if (sy[i] < y0) y0 = sy[i]; if (sy[i] > y1) y1 = sy[i];
    }
    float w = x1 - x0, h = y1 - y0, cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, k = gl_hud_scale;
    for (int i = 0; i < n; i++) {
        float X, Y;
        if (w >= 300 && h >= 400) { X = sx[i] * 1.5f; Y = sy[i] * (272.0f / 533.0f); }        /* full-screen layer */
        else if (w >= 300) { X = sx[i] * 1.5f; Y = 136 + (sy[i] - 266.5f) * k; }               /* full-width bar */
        else if (w >= 180) { X = 240 + (sx[i] - 160) * k; Y = 136 + (sy[i] - 266.5f) * k; }   /* text: keep it together */
        else {
            float ax = cx < 107 ? cx * k : cx > 213 ? 480 - (320 - cx) * k : 240 + (cx - 160) * k;
            /* in the middle column, everything below the crosshair (the reload cylinder and the outline
               you line it up with) moves together with the bottom of the screen */
            int mid = cx >= 107 && cx <= 213;
            float ay = cy < 178 ? cy * k : (cy > 355 || (mid && cy > 295)) ? 272 - (533 - cy) * k : 136 + (cy - 266.5f) * k;
            X = ax + (sx[i] - cx) * k; Y = ay + (sy[i] - cy) * k;
        }
        vbuf[i].x = X / 240 - 1; vbuf[i].y = 1 - Y / 136; vbuf[i].z = sz[i];
    }
    memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1;
}

static void draw(int mode, int count, uint32_t idxp, int itype) {
    if (!va.on || count <= 0) return;
    if (count > MAXV) count = MAXV;
    for (int i = 0; i < count; i++) {
        uint32_t id = idxp ? (itype == 0x1401 ? LD8(idxp + i) : LD16(idxp + 2 * i)) : (uint32_t)i + (uint32_t)itype;
        process(id, &vbuf[i]);
    }
    gs.tex = gs.texture_2d && ta.on ? gl_tex(ctex) : NULL;
    memcpy(gs.proj, stk[1][sp_[1]].m, 64);
    if (gl_landscape) landscape_fix(count);
    be_draw(mode, vbuf, count);
}

/* ---------------------------------------------------------------- GL entry points */
#define G(name) static void G_##name(void)
static float clampf(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

G(glMatrixMode) { uint32_t m = ARG(0); mmode = m == 0x1701 ? 1 : m == 0x1702 ? 2 : 0; }
G(glLoadIdentity) { mat_ident(CUR); }
G(glPushMatrix) { if (sp_[mmode] < 31) { stk[mmode][sp_[mmode] + 1] = *CUR; sp_[mmode]++; } }
G(glPopMatrix) { if (sp_[mmode] > 0) sp_[mmode]--; }
G(glLoadMatrixf) { memcpy(CUR->m, PTR(ARG(0)), 64); }
G(glMultMatrixf) { float m[16]; memcpy(m, PTR(ARG(0)), 64); mult(m); }
static void translate(float x, float y, float z) { float m[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, x,y,z,1 }; mult(m); }
static void scale(float x, float y, float z) { float m[16] = { x,0,0,0, 0,y,0,0, 0,0,z,0, 0,0,0,1 }; mult(m); }
static void rotate(float a, float x, float y, float z) {
    float l = sqrtf(x * x + y * y + z * z); if (l == 0) return; x /= l; y /= l; z /= l;
    float c = cosf(a * 3.14159265358979f / 180), s = sinf(a * 3.14159265358979f / 180), t = 1 - c;
    float m[16] = { t*x*x + c, t*x*y + s*z, t*x*z - s*y, 0,  t*x*y - s*z, t*y*y + c, t*y*z + s*x, 0,
                    t*x*z + s*y, t*y*z - s*x, t*z*z + c, 0,  0, 0, 0, 1 };
    mult(m);
}
G(glTranslatef) { translate(ARGF(0), ARGF(1), ARGF(2)); }
G(glTranslatex) { translate(FX(ARG(0)), FX(ARG(1)), FX(ARG(2))); }
G(glScalex) { scale(FX(ARG(0)), FX(ARG(1)), FX(ARG(2))); }
G(glRotatex) { rotate(FX(ARG(0)), FX(ARG(1)), FX(ARG(2)), FX(ARG(3))); }
static void ortho(float l, float r, float b, float t, float n, float f) {
    float m[16] = { 2 / (r - l),0,0,0, 0,2 / (t - b),0,0, 0,0,-2 / (f - n),0, -(r + l) / (r - l), -(t + b) / (t - b), -(f + n) / (f - n), 1 };
    mult(m);
}
static void frustum(float l, float r, float b, float t, float n, float f) {
    float m[16] = { 2 * n / (r - l),0,0,0, 0,2 * n / (t - b),0,0, (r + l) / (r - l),(t + b) / (t - b),-(f + n) / (f - n),-1, 0,0,-2 * f * n / (f - n),0 };
    mult(m);
}
G(glOrthof) { ortho(ARGF(0), ARGF(1), ARGF(2), ARGF(3), ARGF(4), ARGF(5)); }
G(glOrthox) { ortho(FX(ARG(0)), FX(ARG(1)), FX(ARG(2)), FX(ARG(3)), FX(ARG(4)), FX(ARG(5))); }
G(glFrustumx) { frustum(FX(ARG(0)), FX(ARG(1)), FX(ARG(2)), FX(ARG(3)), FX(ARG(4)), FX(ARG(5))); }

static void set_arr(Arr *a, int size, int type, int stride, uint32_t p) { a->size = size; a->type = type; a->stride = stride; a->ptr = p; }
G(glVertexPointer) { set_arr(&va, (int)ARG(0), (int)ARG(1), (int)ARG(2), ARG(3)); }
G(glColorPointer) { set_arr(&ca, (int)ARG(0), (int)ARG(1), (int)ARG(2), ARG(3)); }
G(glTexCoordPointer) { set_arr(&ta, (int)ARG(0), (int)ARG(1), (int)ARG(2), ARG(3)); }
G(glNormalPointer) { set_arr(&na, 3, (int)ARG(0), (int)ARG(1), ARG(2)); }
static Arr *client(uint32_t c) { return c == 0x8074 ? &va : c == 0x8075 ? &na : c == 0x8076 ? &ca : c == 0x8078 ? &ta : NULL; }
G(glEnableClientState) { Arr *a = client(ARG(0)); if (a) a->on = 1; }
G(glDisableClientState) { Arr *a = client(ARG(0)); if (a) a->on = 0; }

static void cap(uint32_t c, int on) {
    switch (c) {
    case 0x0B44: gs.cull = on; break;
    case 0x0B50: gs.lighting = on; break;
    case 0x0B57: gs.color_material = on; break;
    case 0x0B60: gs.fog = on; break;
    case 0x0B71: gs.depth_test = on; break;
    case 0x0BC0: gs.alpha_test = on; break;
    case 0x0BE2: gs.blend = on; break;
    case 0x0C11: gs.scissor = on; break;
    case 0x0DE1: gs.texture_2d = on; break;
    default: if (c >= 0x4000 && c < 0x4008) gs.light_on[c - 0x4000] = on; break;
    }
}
G(glEnable) { cap(ARG(0), 1); }
G(glDisable) { cap(ARG(0), 0); }
G(glBlendFunc) { gs.blend_src = ARG(0); gs.blend_dst = ARG(1); }
G(glDepthMask) { gs.depth_mask = ARG(0) & 255; }
G(glCullFace) { gs.cull_face = ARG(0); }
G(glFrontFace) { gs.front_face = ARG(0); }
G(glShadeModel) { }
G(glHint) { }
G(glFinish) { }
G(glGetError) { RET(0); }
G(glScissor) { gs.sc[0] = (int)ARG(0); gs.sc[1] = (int)ARG(1); gs.sc[2] = (int)ARG(2); gs.sc[3] = (int)ARG(3); }
G(glClearColor) { gs.clear[0] = ARGF(0); gs.clear[1] = ARGF(1); gs.clear[2] = ARGF(2); gs.clear[3] = ARGF(3); }
G(glClearColorx) { for (int i = 0; i < 4; i++) gs.clear[i] = FX(ARG(i)); }
G(glClear) { be_clear(ARG(0)); }
G(glColor4f) { for (int i = 0; i < 4; i++) cur_col[i] = clampf(ARGF(i)); }
G(glColor4x) { for (int i = 0; i < 4; i++) cur_col[i] = clampf(FX(ARG(i))); }
G(glGetIntegerv) {
    uint32_t p = ARG(0), o = ARG(1);
    if (p == 0x0D33) ST32(o, 512);                        /* MAX_TEXTURE_SIZE */
    else if (p == 0x0BA2) { ST32(o, 0); ST32(o + 4, 0); ST32(o + 8, gs.vp_w); ST32(o + 12, gs.vp_h); }
    else if (p == 0x86A2) ST32(o, 0);                     /* NUM_COMPRESSED_TEXTURE_FORMATS */
    else ST32(o, 0);
}

/* fog */
static void fogv(uint32_t p, const float *v) {
    switch (p) {
    case 0x0B62: gs.fog_density = v[0]; break;
    case 0x0B63: gs.fog_start = v[0]; break;
    case 0x0B64: gs.fog_end = v[0]; break;
    case 0x0B65: gs.fog_mode = (int)v[0]; break;
    case 0x0B66: memcpy(gs.fog_color, v, 16); break;
    }
}
G(glFogx) { uint32_t p = ARG(0); float v = p == 0x0B65 ? (float)ARG(1) : FX(ARG(1)); fogv(p, &v); }
G(glFogxv) { uint32_t p = ARG(0); float v[4]; for (int i = 0; i < 4; i++) v[i] = p == 0x0B65 ? (float)LD32(ARG(1) + 4 * i) : FX(LD32(ARG(1) + 4 * i)); fogv(p, v); }

/* lights and materials */
static void lightv(int li, uint32_t p, const float *v) {
    if (li < 0 || li > 7) return;
    Light *l = &gs.light[li];
    switch (p) {
    case 0x1200: memcpy(l->amb, v, 16); break;
    case 0x1201: memcpy(l->dif, v, 16); break;
    case 0x1202: memcpy(l->spe, v, 16); break;
    case 0x1203: { float e[4]; xform(&stk[0][sp_[0]], v, e); memcpy(l->pos, e, 16); break; }
    case 0x1204: { const Mat *m = &stk[0][sp_[0]];
        for (int r = 0; r < 3; r++) l->spot_dir[r] = m->m[r] * v[0] + m->m[4 + r] * v[1] + m->m[8 + r] * v[2]; break; }
    case 0x1205: l->spot_exp = v[0]; break;
    case 0x1206: l->spot_cut = v[0]; break;
    case 0x1207: l->att[0] = v[0]; break;
    case 0x1208: l->att[1] = v[0]; break;
    case 0x1209: l->att[2] = v[0]; break;
    }
}
static int pcount(uint32_t p) { return p == 0x1203 || p <= 0x1202 || p == 0x1600 || p == 0x1602 ? 4 : p == 0x1204 ? 3 : 1; }
G(glLightf) { float v = ARGF(2); lightv((int)ARG(0) - 0x4000, ARG(1), &v); }
G(glLightfv) { float v[4] = { 0, 0, 0, 1 }; uint32_t p = ARG(1); for (int i = 0; i < pcount(p); i++) v[i] = u2f(LD32(ARG(2) + 4 * i)); lightv((int)ARG(0) - 0x4000, p, v); }
G(glLightxv) { float v[4] = { 0, 0, 0, 1 }; uint32_t p = ARG(1); for (int i = 0; i < pcount(p); i++) v[i] = FX(LD32(ARG(2) + 4 * i)); lightv((int)ARG(0) - 0x4000, p, v); }
G(glLightModelx) { if (ARG(0) == 0x0B53) { float v = FX(ARG(1)); gs.model_amb[0] = gs.model_amb[1] = gs.model_amb[2] = v; } }
static void materialv(uint32_t p, const float *v) {
    switch (p) {
    case 0x1200: memcpy(gs.mat_amb, v, 16); break;
    case 0x1201: memcpy(gs.mat_dif, v, 16); break;
    case 0x1202: memcpy(gs.mat_spe, v, 16); break;
    case 0x1600: memcpy(gs.mat_emi, v, 16); break;
    case 0x1601: gs.shininess = v[0]; break;
    case 0x1602: memcpy(gs.mat_amb, v, 16); memcpy(gs.mat_dif, v, 16); break;
    }
}
G(glMaterialf) { float v = ARGF(2); materialv(ARG(1), &v); }
G(glMaterialx) { float v = FX(ARG(2)); materialv(ARG(1), &v); }
G(glMaterialfv) { float v[4]; uint32_t p = ARG(1); for (int i = 0; i < pcount(p); i++) v[i] = u2f(LD32(ARG(2) + 4 * i)); materialv(p, v); }
G(glMaterialxv) { float v[4]; uint32_t p = ARG(1); for (int i = 0; i < pcount(p); i++) v[i] = FX(LD32(ARG(2) + 4 * i)); materialv(p, v); }

/* texture environment */
static void texenv(uint32_t p, float v) { if (p == 0x2200) gs.tex_env = (int)v; }
G(glTexEnvf) { texenv(ARG(1), ARGF(2)); }
G(glTexEnvx) { texenv(ARG(1), ARG(1) == 0x2200 ? (float)ARG(2) : FX(ARG(2))); }
G(glTexEnvxv) { if (ARG(1) == 0x2201) for (int i = 0; i < 4; i++) gs.tex_env_col[i] = FX(LD32(ARG(2) + 4 * i)); }

/* textures */
G(glGenTextures) {
    int n = (int)ARG(0); uint32_t o = ARG(1);
    for (int i = 0; i < n; i++) {
        int id = 0;
        for (int k = 1; k < ntex; k++) if (!texs[k].used) { id = k; break; }
        if (!id) { texs = (Tex *)realloc(texs, (ntex + 16) * sizeof(Tex)); memset(texs + ntex, 0, 16 * sizeof(Tex)); id = ntex; ntex += 16; }
        memset(&texs[id], 0, sizeof(Tex)); texs[id].used = 1; texs[id].min = 0x2601; texs[id].mag = 0x2601; texs[id].wrap_s = texs[id].wrap_t = 0x2901;
        ST32(o + 4 * i, id);
    }
}
G(glDeleteTextures) {
    int n = (int)ARG(0);
    for (int i = 0; i < n; i++) { int id = (int)LD32(ARG(1) + 4 * i); Tex *t = gl_tex(id); if (t) { be_tex_free(t); free(t->px); memset(t, 0, sizeof *t); } }
}
G(glBindTexture) { ctex = (int)ARG(1); Tex *t = gl_tex(ctex); if (t) t->used = 1; }
static void texparam(uint32_t p, int v) {
    Tex *t = gl_tex(ctex); if (!t) return;
    if (p == 0x2800) t->mag = v; else if (p == 0x2801) t->min = v; else if (p == 0x2802) t->wrap_s = v; else if (p == 0x2803) t->wrap_t = v;
    t->dirty = 1;
}
G(glTexParameterf) { texparam(ARG(1), (int)ARGF(2)); }
G(glTexParameteri) { texparam(ARG(1), (int)ARG(2)); }
G(glTexParameterx) { texparam(ARG(1), (int)ARG(2)); }

/* any format -> RGBA8888 */
static uint32_t *to_rgba(int w, int h, uint32_t fmt, uint32_t type, const uint8_t *s) {
    uint32_t *o = (uint32_t *)malloc((size_t)w * h * 4);
    if (!o) return NULL;
    for (int i = 0; i < w * h; i++) {
        uint32_t r = 255, g = 255, b = 255, a = 255;
        if (type == 0x1401) {
            switch (fmt) {
            case 0x1908: r = s[0]; g = s[1]; b = s[2]; a = s[3]; s += 4; break;
            case 0x1907: r = s[0]; g = s[1]; b = s[2]; s += 3; break;
            case 0x1906: a = s[0]; s += 1; break;
            case 0x1909: r = g = b = s[0]; s += 1; break;
            case 0x190A: r = g = b = s[0]; a = s[1]; s += 2; break;
            default: s += 4; break;
            }
        } else {
            uint32_t v = s[0] | s[1] << 8; s += 2;
            if (type == 0x8363) { r = (v >> 11) * 255 / 31; g = ((v >> 5) & 63) * 255 / 63; b = (v & 31) * 255 / 31; }
            else if (type == 0x8033) { r = (v >> 12) * 17; g = ((v >> 8) & 15) * 17; b = ((v >> 4) & 15) * 17; a = (v & 15) * 17; }
            else if (type == 0x8034) { r = (v >> 11) * 255 / 31; g = ((v >> 6) & 31) * 255 / 31; b = ((v >> 1) & 31) * 255 / 31; a = (v & 1) * 255; }
        }
        o[i] = r | g << 8 | b << 16 | a << 24;
    }
    return o;
}
G(glTexImage2D) {
    int level = (int)ARG(1), w = (int)ARG(3), h = (int)ARG(4);
    uint32_t fmt = ARG(6), type = ARG(7), p = ARG(8);
    Tex *t = gl_tex(ctex); if (!t || level != 0) return;
    if ((w & (w - 1)) || (h & (h - 1))) host_log("texture not a power of two: %dx%d", w, h);
    free(t->px);
    t->w = w; t->h = h; t->has_alpha = fmt == 0x1908 || fmt == 0x1906 || fmt == 0x190A || type == 0x8033 || type == 0x8034;
    t->px = p ? to_rgba(w, h, fmt, type, (const uint8_t *)PTR(p)) : (uint32_t *)calloc((size_t)w * h, 4);
    if (!t->px) { extern uint32_t mem_free(void); host_fatal("Out of memory (texture %dx%d, %u in use).", w, h, mem_free()); return; }
    t->dirty = 1;
    be_tex_upload(t);
}
/* OES_compressed_paletted_texture: palette, then 4- or 8-bit indices (level 0 only) */
G(glCompressedTexImage2D) {
    uint32_t fmt = ARG(2); int w = (int)ARG(3), h = (int)ARG(4); const uint8_t *d = (const uint8_t *)PTR(ARG(7));
    Tex *t = gl_tex(ctex);
    if (!t || fmt < 0x8B90 || fmt > 0x8B99) { host_log("compressed texture %x not supported", fmt); return; }
    int bits8 = fmt >= 0x8B95, kind = (fmt - 0x8B90) % 5, ncol = bits8 ? 256 : 16;
    int psz = kind == 0 ? 3 : kind == 1 ? 4 : 2;
    uint32_t pal[256];
    for (int i = 0; i < ncol; i++) {
        const uint8_t *p = d + i * psz; uint32_t r = 255, g = 255, b = 255, a = 255, v = p[0] | p[1] << 8;
        if (kind == 0) { r = p[0]; g = p[1]; b = p[2]; }
        else if (kind == 1) { r = p[0]; g = p[1]; b = p[2]; a = p[3]; }
        else if (kind == 2) { r = (v >> 11) * 255 / 31; g = ((v >> 5) & 63) * 255 / 63; b = (v & 31) * 255 / 31; }
        else if (kind == 3) { r = (v >> 12) * 17; g = ((v >> 8) & 15) * 17; b = ((v >> 4) & 15) * 17; a = (v & 15) * 17; }
        else { r = (v >> 11) * 255 / 31; g = ((v >> 6) & 31) * 255 / 31; b = ((v >> 1) & 31) * 255 / 31; a = (v & 1) * 255; }
        pal[i] = r | g << 8 | b << 16 | a << 24;
    }
    const uint8_t *ix = d + ncol * psz;
    free(t->px);
    t->w = w; t->h = h; t->has_alpha = kind == 1 || kind >= 3;
    t->px = (uint32_t *)malloc((size_t)w * h * 4);
    for (int i = 0; i < w * h; i++) t->px[i] = pal[bits8 ? ix[i] : (i & 1 ? ix[i >> 1] & 15 : ix[i >> 1] >> 4)];
    t->dirty = 1;
    be_tex_upload(t);
}

G(glDrawArrays) { draw((int)ARG(0), (int)ARG(2), 0, (int)ARG(1)); }
G(glDrawElements) { draw((int)ARG(0), (int)ARG(1), ARG(3), (int)ARG(2)); }

typedef struct { const char *name; HostFn fn; } GlFn;
#define E(n) { #n, G_##n }
static const GlFn glfns[] = {
    E(glMatrixMode), E(glLoadIdentity), E(glPushMatrix), E(glPopMatrix), E(glLoadMatrixf), E(glMultMatrixf), E(glTranslatef),
    E(glTranslatex), E(glScalex), E(glRotatex), E(glOrthof), E(glOrthox), E(glFrustumx), E(glVertexPointer), E(glColorPointer),
    E(glTexCoordPointer), E(glNormalPointer), E(glEnableClientState), E(glDisableClientState), E(glEnable), E(glDisable),
    E(glBlendFunc), E(glDepthMask), E(glCullFace), E(glFrontFace), E(glShadeModel), E(glHint), E(glFinish), E(glGetError),
    E(glScissor), E(glClearColor), E(glClearColorx), E(glClear), E(glColor4f), E(glColor4x), E(glGetIntegerv), E(glFogx),
    E(glFogxv), E(glLightf), E(glLightfv), E(glLightxv), E(glLightModelx), E(glMaterialf), E(glMaterialx), E(glMaterialfv),
    E(glMaterialxv), E(glTexEnvf), E(glTexEnvx), E(glTexEnvxv), E(glGenTextures), E(glDeleteTextures), E(glBindTexture),
    E(glTexParameterf), E(glTexParameteri), E(glTexParameterx), E(glTexImage2D), E(glCompressedTexImage2D),
    E(glDrawArrays), E(glDrawElements),
};
void gles_imports(const char *name, HostFn *out) {
    for (size_t i = 0; i < sizeof glfns / sizeof glfns[0]; i++) if (!strcmp(glfns[i].name, name)) { *out = glfns[i].fn; return; }
}
/* the recompiled code calls imports directly as H_<name> */
#define W(n) void H_##n(void) { G_##n(); }
W(glMatrixMode) W(glLoadIdentity) W(glPushMatrix) W(glPopMatrix) W(glLoadMatrixf) W(glMultMatrixf) W(glTranslatef)
W(glTranslatex) W(glScalex) W(glRotatex) W(glOrthof) W(glOrthox) W(glFrustumx) W(glVertexPointer) W(glColorPointer)
W(glTexCoordPointer) W(glNormalPointer) W(glEnableClientState) W(glDisableClientState) W(glEnable) W(glDisable)
W(glBlendFunc) W(glDepthMask) W(glCullFace) W(glFrontFace) W(glShadeModel) W(glHint) W(glFinish) W(glGetError)
W(glScissor) W(glClearColor) W(glClearColorx) W(glClear) W(glColor4f) W(glColor4x) W(glGetIntegerv) W(glFogx)
W(glFogxv) W(glLightf) W(glLightfv) W(glLightxv) W(glLightModelx) W(glMaterialf) W(glMaterialx) W(glMaterialfv)
W(glMaterialxv) W(glTexEnvf) W(glTexEnvx) W(glTexEnvxv) W(glGenTextures) W(glDeleteTextures) W(glBindTexture)
W(glTexParameterf) W(glTexParameteri) W(glTexParameterx) W(glTexImage2D) W(glCompressedTexImage2D)
W(glDrawArrays) W(glDrawElements)
