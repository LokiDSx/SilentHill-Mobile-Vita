/* Primitive assembly, face culling and near-plane clipping, shared by the backends. */
#include "gles.h"
#include <string.h>

void be_tri(const Vtx *a, const Vtx *b, const Vtx *c);   /* backend: one clipped triangle in eye space */

static void clipc(const Vtx *v, float *o) {
    const float *m = gs.proj;
    for (int r = 0; r < 4; r++) o[r] = m[r] * v->x + m[4 + r] * v->y + m[8 + r] * v->z + m[12 + r];
}
static void lerp(Vtx *o, const Vtx *a, const Vtx *b, float t) {
    o->x = a->x + (b->x - a->x) * t; o->y = a->y + (b->y - a->y) * t; o->z = a->z + (b->z - a->z) * t;
    o->u = a->u + (b->u - a->u) * t; o->v = a->v + (b->v - a->v) * t;
    for (int k = 0; k < 4; k++) o->c[k] = a->c[k] + (b->c[k] - a->c[k]) * t;
}

/* Clip against the near and far planes and a guard band around the screen.  The PSP drops a whole
 * triangle when a corner lands far outside the screen, so big walls next to the camera vanished:
 * cutting them down here keeps every corner close to the visible area. */
#define GUARD 1.5f
static float pdist(const float *c, int p) {
    switch (p) {
    case 0: return c[2] + c[3];            /* near */
    case 1: return c[3] - c[2];            /* far */
    case 2: return GUARD * c[3] + c[0];    /* left */
    case 3: return GUARD * c[3] - c[0];    /* right */
    case 4: return GUARD * c[3] + c[1];    /* bottom */
    default: return GUARD * c[3] - c[1];   /* top */
    }
}

static void tri(const Vtx *a, const Vtx *b, const Vtx *c) {
    float ca[4], cb[4], cc[4];
    clipc(a, ca); clipc(b, cb); clipc(c, cc);
    /* trivial rejection */
    if (ca[0] > ca[3] && cb[0] > cb[3] && cc[0] > cc[3]) return;
    if (ca[0] < -ca[3] && cb[0] < -cb[3] && cc[0] < -cc[3]) return;
    if (ca[1] > ca[3] && cb[1] > cb[3] && cc[1] > cc[3]) return;
    if (ca[1] < -ca[3] && cb[1] < -cb[3] && cc[1] < -cc[3]) return;
    int mask = 0;
    for (int p = 0; p < 6; p++) {
        float da = pdist(ca, p), db = pdist(cb, p), dc = pdist(cc, p);
        if (da < 0 && db < 0 && dc < 0) return;
        if (da < 0 || db < 0 || dc < 0) mask |= 1 << p;
    }
    if (!mask) {
        if (gs.cull) {
            float ax = ca[0] / ca[3], ay = ca[1] / ca[3], bx = cb[0] / cb[3], by = cb[1] / cb[3], cx = cc[0] / cc[3], cy = cc[1] / cc[3];
            float area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
            int front = gs.front_face == 0x901 ? area > 0 : area < 0;
            if (gs.cull_face == 0x408 || (gs.cull_face == 0x405 && !front) || (gs.cull_face == 0x404 && front)) return;
        }
        be_tri(a, b, c); return;
    }
    Vtx buf[2][12]; float cl[2][12][4]; int n = 3, cur = 0;
    buf[0][0] = *a; buf[0][1] = *b; buf[0][2] = *c;
    memcpy(cl[0][0], ca, 16); memcpy(cl[0][1], cb, 16); memcpy(cl[0][2], cc, 16);
    for (int p = 0; p < 6; p++) {
        if (!(mask >> p & 1)) continue;
        int m = 0, nx = cur ^ 1;
        for (int i = 0; i < n && m < 11; i++) {
            int j = (i + 1) % n;
            float di = pdist(cl[cur][i], p), dj = pdist(cl[cur][j], p);
            if (di >= 0) { buf[nx][m] = buf[cur][i]; memcpy(cl[nx][m], cl[cur][i], 16); m++; }
            if ((di >= 0) != (dj >= 0)) {
                float t = di / (di - dj);
                lerp(&buf[nx][m], &buf[cur][i], &buf[cur][j], t);
                for (int k = 0; k < 4; k++) cl[nx][m][k] = cl[cur][i][k] + (cl[cur][j][k] - cl[cur][i][k]) * t;
                m++;
            }
        }
        n = m; cur = nx;
        if (n < 3) return;
    }
    if (gs.cull) {   /* cull on the clipped polygon (every w is positive now) */
        float area = 0;
        for (int i = 0; i < n; i++) { int j = (i + 1) % n; float *p = cl[cur][i], *q = cl[cur][j];
            area += (p[0] / p[3]) * (q[1] / q[3]) - (q[0] / q[3]) * (p[1] / p[3]); }
        int front = gs.front_face == 0x901 ? area > 0 : area < 0;
        if (gs.cull_face == 0x408 || (gs.cull_face == 0x405 && !front) || (gs.cull_face == 0x404 && front)) return;
    }
    for (int i = 1; i + 1 < n; i++) be_tri(&buf[cur][0], &buf[cur][i], &buf[cur][i + 1]);
}

void tri_assemble(int mode, const Vtx *v, int n) {
    if (mode == 4) for (int i = 0; i + 2 < n; i += 3) tri(&v[i], &v[i + 1], &v[i + 2]);
    else if (mode == 5) for (int i = 0; i + 2 < n; i++) { if (i & 1) tri(&v[i + 1], &v[i], &v[i + 2]); else tri(&v[i], &v[i + 1], &v[i + 2]); }
    else if (mode == 6) for (int i = 1; i + 1 < n; i++) tri(&v[0], &v[i], &v[i + 1]);
}
