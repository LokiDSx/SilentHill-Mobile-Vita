/* Host for "Silent Hill: The Escape" (2010 J2ME): runs the game's own code in the small VM,
 * turns PSP / PC controls into phone keys, puts the 240x320 phone screen on a 480x272 one,
 * shows the game in English, and plays the game's music file. */
#include "esc_host.h"
#include "jvm.h"
#include "midp.h"
#include "sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

extern const struct { uint32_t h; int n; const char *en; } esc_text[];
extern const int esc_text_n;

#define RGB(r, g, b) (0xFF000000u | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r))
enum { K_UP = -1, K_DOWN = -2, K_LEFT = -3, K_RIGHT = -4, K_FIRE = -5, K_LSOFT = -6, K_RSOFT = -7, K_0 = 48, K_9 = 57 };

static Thread *ev, *game;
static int started, failed, view_vertical, music_on = -1;
static char dir_[512], msg[160];
static uint32_t prev_held, frame_count;
static char settings_path[600];

static void host_log(const char *fmt, ...) {
#ifdef PC_BUILD
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr);
#else
    (void)fmt;
#endif
}

/* ------------------------------------------------------------- English text */
static const char *translate(const uint16_t *s, int n, int *outlen) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) { h ^= s[i] & 0xFF; h *= 16777619u; h ^= s[i] >> 8; h *= 16777619u; }
    for (int i = 0; i < esc_text_n; i++) if (esc_text[i].h == h && esc_text[i].n == n) { *outlen = (int)strlen(esc_text[i].en); return esc_text[i].en; }
    return NULL;
}

/* pictures with Chinese words in them get English labels drawn in their place */
static void fill(Image *im, int x0, int y0, int x1, int y1, uint32_t c) {
    for (int y = y0; y < y1 && y < im->h; y++) for (int x = x0; x < x1 && x < im->w; x++) if (x >= 0 && y >= 0) im->px[y * im->w + x] = c;
}
static uint32_t at(Image *im, int x, int y) { return im->px[y * im->w + x]; }
static uint32_t brightest(Image *im) {
    uint32_t best = RGB(240, 150, 40); int bv = -1;
    for (int i = 0; i < im->w * im->h; i++) { uint32_t c = im->px[i]; if (!(c >> 24)) continue; int v = (c & 255) + ((c >> 8) & 255); if (v > bv && (c & 255) > ((c >> 16) & 255) + 60) { bv = v; best = c; } }
    return best;
}
static void label(Image *im, int x0, int y0, int x1, int y1, const char *t, uint32_t bg, uint32_t fg, int center) {
    fill(im, x0, y0, x1, y1, bg);
    int w = midp_text_width(t), x = center ? x0 + ((x1 - x0) - w) / 2 : x0 + 1, y = y0 + ((y1 - y0) - 12) / 2 - 1;
    midp_text(im->px, im->w, im->w, im->h, x, y, t, fg, 0);
}
static Image *image_hook(const char *name, Image *im) {
    if (!strcmp(name, "buy.png") || !strcmp(name, "cancel.png") || !strcmp(name, "btn0.png")) {
        uint32_t bg = at(im, 3, im->h / 2), fg = brightest(im);
        label(im, 3, 3, im->w - 3, im->h - 3, !strcmp(name, "buy.png") ? "Get" : !strcmp(name, "cancel.png") ? "Cancel" : "Start", bg, fg, 1);
    } else if (!strcmp(name, "time.png") || !strcmp(name, "money.png") || !strcmp(name, "goal.png")) {
        uint32_t bg = at(im, im->w - 12, im->h / 2), fg = brightest(im);
        label(im, 3, 3, 36, im->h - 3, !strcmp(name, "time.png") ? "Time:" : !strcmp(name, "money.png") ? "Cash:" : "Goal:", bg, fg, 0);
    } else if (!strcmp(name, "menu.png")) {
        static const char *rows[7] = { "New Game", "Help", "About", "Sound: On", "Sound: Off", "Quit", "Resume" };
        uint32_t fg = RGB(255, 255, 255);
        int nw = 0;                       /* English is wider than the original labels: widen the picture (it is drawn centred) */
        for (int r = 0; r < 7; r++) { int w = midp_text_width(rows[r]) + 8; if (w > nw) nw = w; }
        if (nw > im->w) { free(im->px); im->w = nw; im->px = (uint32_t *)malloc((size_t)nw * im->h * 4); }
        memset(im->px, 0, (size_t)im->w * im->h * 4);
        int rh = im->h / 7;
        for (int r = 0; r < 7; r++) {
            int w = midp_text_width(rows[r]);
            midp_text(im->px, im->w, im->w, im->h, (im->w - w) / 2, r * rh + (rh - 12) / 2 - 1, rows[r], fg, 0);
        }
    } else if (!strcmp(name, "buymenu.png")) {
        uint32_t fg = brightest(im), bg = at(im, im->w / 2, 8);
        label(im, im->w / 2 - 34, 2, im->w / 2 + 34, 15, "ITEMS", bg, fg, 1);
    }
    return im;
}

/* free shop: the item shop (method r of class b) checks and subtracts a price from the cash
 * field k; those price constants are set to 0 so every item can be taken for free */
static void patch(Class *c) {
    if (strcmp(c->name, "b")) return;
    for (int i = 0; i < c->nmethods; i++) {
        Method *m = &c->methods[i];
        if (strcmp(m->name, "r") || strcmp(m->desc, "()V") || !m->code) continue;
        int n = 0;
        for (int p = 0; p + 5 < m->code_len; p++) {
            if (m->code[p] != 0xb4 || m->code[p + 3] != 0x11) continue;
            int idx = (m->code[p + 1] << 8) | m->code[p + 2];
            if (idx <= 0 || idx >= c->cpn || c->cp[idx].tag != 9) continue;
            CPEntry *nt = &c->cp[c->cp[idx].r.b];
            if (strcmp(c->cp[nt->r.a].utf, "k") || strcmp(c->cp[nt->r.b].utf, "I")) continue;
            m->code[p + 4] = 0; m->code[p + 5] = 0; n++;
        }
        host_log("free shop: %d prices set to 0", n);
    }
}

/* ------------------------------------------------------------- setup */
static void seed_unlocked(void) {   /* this copy fakes its SMS unlock anyway; skip the dialog */
    char p[700]; snprintf(p, sizeof p, "%s/rms_xmonv.dat", dir_);
    FILE *f = fopen(p, "rb");
    if (f) { fclose(f); return; }
    f = fopen(p, "wb"); if (f) { unsigned char rec[5] = { 1, 0, 0, 0, 100 }; fwrite(rec, 1, 5, f); fclose(f); }
}
static void load_settings(void) { FILE *f = fopen(settings_path, "rb"); if (f) { if (fscanf(f, "%d", &view_vertical) != 1) view_vertical = 0; fclose(f); } }
static void save_settings(void) { FILE *f = fopen(settings_path, "wb"); if (f) { fprintf(f, "%d\n", view_vertical); fclose(f); } }

int esc_init(const char *dir) {
    snprintf(dir_, sizeof dir_, "%s", dir);
    snprintf(midp_dir, sizeof midp_dir, "%s", dir);
    snprintf(settings_path, sizeof settings_path, "%s/settings.dat", dir);
    vm_log = host_log;
    char p[700];
    snprintf(p, sizeof p, "%s/game.jar", dir);
    if (vm_open_jar(p) != 0) return -1;
    snprintf(p, sizeof p, "%s/esc_font.bin", dir);
    if (midp_load_font(p) != 0) return -2;
    vm_translate = translate;
    vm_patch = patch;
    midp_image_hook = image_hook;
    seed_unlocked();
    load_settings();
    ev = vm_thread_new();
    Class *mc = vm_class("MainGame");
    if (!mc || mc->is_lib) return -3;
    Obj *m = vm_new(mc);
    Val a[1]; a[0].a = m; Val r;
    Method *init = vm_find_method(mc, "<init>", "()V");
    if (!init || vm_call_sync(ev, init, a, &r) == N_THROW) return -4;
    Method *sa = vm_find_method(mc, "startApp", "()V");
    if (sa) vm_call_sync(ev, sa, a, &r);
    game = vm_nthreads > 1 ? vm_threads[1] : NULL;
    if (!game) return -5;
    started = 1;
    return 0;
}

static void key(const char *m, int code) {
    if (!midp_current) return;
    Method *k = vm_find_method(midp_current->cls, m, "(I)V"); if (!k) return;
    Val a[2]; a[0].a = midp_current; a[1].i = code; Val r;
    vm_call_sync(ev, k, a, &r);
}

static int music_flag(void) {           /* the game's "Sound: On/Off" setting (static boolean b.u) */
    Class *b = vm_class("b");
    for (int i = 0; b && i < b->nfields; i++)
        if (b->fields[i].is_static && !strcmp(b->fields[i].name, "u") && !strcmp(b->fields[i].desc, "Z")) return b->statics[b->fields[i].slot].i != 0;
    return 0;
}

/* ------------------------------------------------------------- screen */
/* bilinear scaling with precomputed sample positions (integer only: this runs every frame on the PSP) */
static inline uint32_t lerp4(uint32_t a, uint32_t b, uint32_t c, uint32_t e, unsigned wx, unsigned wy) {
    uint32_t rb0 = ((a & 0xFF00FF) * (256 - wx) + (b & 0xFF00FF) * wx) >> 8 & 0xFF00FF, g0 = ((a & 0xFF00) * (256 - wx) + (b & 0xFF00) * wx) >> 8 & 0xFF00;
    uint32_t rb1 = ((c & 0xFF00FF) * (256 - wx) + (e & 0xFF00FF) * wx) >> 8 & 0xFF00FF, g1 = ((c & 0xFF00) * (256 - wx) + (e & 0xFF00) * wx) >> 8 & 0xFF00;
    return 0xFF000000u | ((rb0 * (256 - wy) + rb1 * wy) >> 8 & 0xFF00FF) | ((g0 * (256 - wy) + g1 * wy) >> 8 & 0xFF00);
}
/* sample position of output pixel i when n source pixels are spread over m output pixels: index and weight */
static void sample_table(int n, int m, uint16_t *idx, uint8_t *wt) {
    for (int i = 0; i < m; i++) {
        int f = (int)(((long long)i * 2 + 1) * n * 256 / (2 * m)) - 128; if (f < 0) f = 0;
        int k = f >> 8, w = f & 255; if (k >= n - 1) { k = n - 2; w = 255; }
        idx[i] = (uint16_t)k; wt[i] = (uint8_t)w;
    }
}
static void blit_fit(uint32_t *fb, int stride) {          /* 240x320 -> 204x272 */
    enum { W = 204, H = 272, X0 = (480 - W) / 2 };
    static uint16_t xi[W], yi[H]; static uint8_t xw[W], yw[H]; static int ready;
    if (!ready) { sample_table(240, W, xi, xw); sample_table(320, H, yi, yw); ready = 1; }
    for (int y = 0; y < H; y++) {
        const uint32_t *r0 = &midp_fb[yi[y] * 240], *r1 = r0 + 240; unsigned wy = yw[y];
        uint32_t *d = &fb[y * stride + X0];
        for (int x = 0; x < W; x++) { int k = xi[x]; d[x] = lerp4(r0[k], r0[k + 1], r1[k], r1[k + 1], xw[x], wy); }
    }
}
/* PSP turned on its side (left edge down): the phone screen fills the height, 362x272 */
static void blit_vertical(uint32_t *fb, int stride) {
    enum { W = 362, H = 272, X0 = (480 - W) / 2 };
    static uint16_t gxi[H], gyi[W]; static uint8_t gxw[H], gyw[W]; static int ready;
    if (!ready) {
        sample_table(240, H, gxi, gxw);                  /* PSP y -> phone x */
        uint16_t t[W]; uint8_t tw[W]; sample_table(320, W, t, tw);
        for (int x = 0; x < W; x++) { gyi[x] = t[W - 1 - x]; gyw[x] = tw[W - 1 - x]; }   /* PSP x -> phone y (reversed) */
        ready = 1;
    }
    for (int y = 0; y < H; y++) {
        int gx = gxi[y]; unsigned wx = gxw[y];
        uint32_t *d = &fb[y * stride + X0];
        for (int x = 0; x < W; x++) {
            const uint32_t *r0 = &midp_fb[gyi[x] * 240 + gx], *r1 = r0 + 240;
            d[x] = lerp4(r0[0], r0[1], r1[0], r1[1], wx, gyw[x]);
        }
    }
}
static void text(uint32_t *fb, int stride, int x, int y, const char *s, uint32_t c) { midp_text(fb, stride, 480, 272, x, y, s, c, 0); }

/* ------------------------------------------------------------- frame */
static int remap(uint32_t held) {        /* PSP buttons -> which phone direction, honouring the sideways view */
    return (int)held;
}
uint32_t (*esc_clock_us)(void);          /* optional, for timing statistics */
uint32_t esc_t_vm, esc_t_blit, esc_t_panel, esc_n_iter;
#define TICK() (esc_clock_us ? esc_clock_us() : 0)
void esc_step(const EscPad *pad, uint32_t ms) {
    frame_count++;
    if (!started) return;
    if (pad->pressed & ESC_B_SELECT) { view_vertical = !view_vertical; save_settings(); }

    /* controls -> phone keys */
    uint32_t held = pad->held;
    if (pad->lx < -50) held |= ESC_B_LEFT; if (pad->lx > 50) held |= ESC_B_RIGHT;
    if (pad->ly < -50) held |= ESC_B_UP;   if (pad->ly > 50) held |= ESC_B_DOWN;
    if (view_vertical) {                   /* sideways: the d-pad turns with the screen */
        uint32_t d = held & (ESC_B_UP | ESC_B_DOWN | ESC_B_LEFT | ESC_B_RIGHT), n = 0;
        if (d & ESC_B_RIGHT) n |= ESC_B_UP;
        if (d & ESC_B_DOWN)  n |= ESC_B_RIGHT;
        if (d & ESC_B_LEFT)  n |= ESC_B_DOWN;
        if (d & ESC_B_UP)    n |= ESC_B_LEFT;
        held = (held & ~(ESC_B_UP | ESC_B_DOWN | ESC_B_LEFT | ESC_B_RIGHT)) | n;
    }
    held = (uint32_t)remap(held);
    static const struct { uint32_t bit; int code; } map[] = {
        { ESC_B_UP, K_UP }, { ESC_B_DOWN, K_DOWN }, { ESC_B_LEFT, K_LEFT }, { ESC_B_RIGHT, K_RIGHT },
        { ESC_B_CROSS, K_FIRE }, { ESC_B_CIRCLE, K_RSOFT }, { ESC_B_START, K_LSOFT }, { ESC_B_TRI, K_0 }, { ESC_B_SQUARE, K_9 },
    };
    if (!failed && !midp_exit) {
        for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
            int now = (held & map[i].bit) != 0, was = (prev_held & map[i].bit) != 0;
            if (now && !was) key("keyPressed", map[i].code);
            if (!now && was) key("keyReleased", map[i].code);
        }
    }
    prev_held = held;

    /* run the game's own loop at its own pace (it sleeps 25 ms per step) */
    uint32_t t0 = TICK();
    if (!failed && !midp_exit) {
        for (int n = 0; n < 2; n++) {
            esc_n_iter++;
            uint32_t due = game->wake_ms ? game->wake_ms : ms;
            if (due > ms + 1) break;
            int r = vm_run(game, due);
            if (r == N_THROW) { failed = 1; snprintf(msg, sizeof msg, "The game stopped unexpectedly."); break; }
            if (r == N_EXIT || midp_exit) break;
        }
        /* far behind (a slow moment): let the game carry on from now instead of racing to catch up */
        if (game->wake_ms && game->wake_ms + 60 < ms) game->wake_ms = ms;
    }

    /* music: the game's own sound setting turns its music file on and off */
    int m = music_flag();
    if (m != music_on) {
        music_on = m;
        int len; const uint8_t *mid = vm_resource("1.MID", &len);
        if (m && mid) sound_play(mid, len, -1); else sound_stop();
    }

    esc_t_vm += TICK() - t0;
}

/* the side panel (black with the controls), drawn over the whole 480x272 screen */
static uint32_t panel[2][272 * 480]; static int panel_ready;
static void make_panel(void) {
    if (panel_ready) return;
    for (int k = 0; k < 2; k++) for (int i = 0; i < 272 * 480; i++) panel[k][i] = 0xFF000000u;
    uint32_t *pf = panel[0];
    uint32_t dim = RGB(110, 104, 92), ink = RGB(200, 192, 176), red = RGB(170, 40, 30);
    text(pf, 480, 12, 14, "SILENT HILL", ink);
    text(pf, 480, 12, 28, "THE ESCAPE", red);
    static const char *help[][2] = { { "D-pad", "move" }, { "X", "use / OK" }, { "O", "back" }, { "START", "menu, shop" } };
    for (int i = 0; i < 4; i++) { text(pf, 480, 12, 64 + i * 18, help[i][0], ink); text(pf, 480, 66, 64 + i * 18, help[i][1], dim); }
    text(pf, 480, 12, 150, "Bottom buttons:", ink);
    text(pf, 480, 12, 168, "left = START", dim);
    text(pf, 480, 12, 186, "right = O", dim);
    text(pf, 480, 352, 236, "SELECT: turn", dim);
    text(pf, 480, 352, 250, "the PSP sideways", dim);
    panel_ready = 1;
}
int esc_vertical(void) { return view_vertical; }
const uint32_t *esc_screen(void) { return midp_fb; }   /* the phone screen, 240x320 */
void esc_panel(uint32_t *fb, int stride) {
    make_panel();
    const uint32_t *pf = panel[view_vertical ? 1 : 0];
    for (int y = 0; y < 272; y++) memcpy(&fb[y * stride], &pf[y * 480], 480 * 4);
}
/* "Thanks for playing." / error message over the middle of the screen */
void esc_overlay(uint32_t *fb, int stride) {
    if (!started) { text(fb, stride, 120, 120, "The game data could not be loaded.", RGB(220, 80, 60)); return; }
    if (failed || midp_exit) {
        const char *t = failed ? msg : "Thanks for playing.";
        int w = midp_text_width(t);
        for (int y = 120; y < 150; y++) for (int x = 240 - w / 2 - 12; x < 240 + w / 2 + 12; x++) fb[y * stride + x] = 0xFF000000u;
        text(fb, stride, 240 - w / 2, 128, t, RGB(220, 210, 190));
    }
}

/* everything in software (PC) */
void esc_frame(uint32_t *fb, int stride, const EscPad *pad, uint32_t ms) {
    esc_step(pad, ms);
    if (!started) { for (int y = 0; y < 272; y++) for (int x = 0; x < 480; x++) fb[y * stride + x] = 0xFF000000u; esc_overlay(fb, stride); return; }
    make_panel();
    uint32_t t1 = TICK();
    const uint32_t *pf = panel[view_vertical ? 1 : 0];
    int l = view_vertical ? (480 - 362) / 2 : (480 - 204) / 2, rr = 480 - l;
    for (int y = 0; y < 272; y++) {
        memcpy(&fb[y * stride], &pf[y * 480], (size_t)l * 4);
        memcpy(&fb[y * stride + rr], &pf[y * 480 + rr], (size_t)(480 - rr) * 4);
    }
    uint32_t t2 = TICK(); esc_t_panel += t2 - t1;
    if (view_vertical) blit_vertical(fb, stride); else blit_fit(fb, stride);
    esc_t_blit += TICK() - t2;
    esc_overlay(fb, stride);
}

int esc_finished(void) { return midp_exit || failed; }

/* the sound engine is shared with another game in the PC launcher: start our music again on return */
void esc_sound_reset(void) { music_on = -1; }

/* stop the game and free it, so esc_init can start it again (PC launcher) */
void esc_shutdown(void) {
    sound_stop();
    vm_reset(); midp_reset();
    ev = game = NULL; started = failed = 0; music_on = -1; prev_held = frame_count = 0; msg[0] = 0;
}

#ifdef PC_BUILD
/* test hook: open the between-levels shop directly */
void esc_debug_shop(void) {
    Class *b = vm_class("b");
    for (int i = 0; i < b->nfields; i++)
        if (b->fields[i].is_static && !strcmp(b->fields[i].name, "f") && !strcmp(b->fields[i].desc, "I")) b->statics[b->fields[i].slot].i = 6;
    Method *j = vm_find_method(b, "j", "()V");
    if (j && midp_current) { Val a[1]; a[0].a = midp_current; Val r; vm_call_sync(ev, j, a, &r); }
}
#endif
