/* UI layer: room view on the left (240x272), text / menu / inventory panel on the right. */
#include "game.h"
#include "ink.h"
#include "sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

Image *item_current_image(Item *it);

#define RGB(r,g,b) (0xFF000000u | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r))
/* the 256x256 room is shown 1:1 in the middle of the 480x272 screen */
/* the 256x256 room is scaled into a view rectangle (VX,VY,VW,VH); SELECT switches the size */
enum { VM_FIT, VM_WIDE, VM_FULL, VM_COUNT };
static int view_mode = VM_WIDE;
static int VX = 60, VY = 0, VW = 360, VH = 272;
#define WX(x) (VX + (x) * VW / 256)
#define WY(y) (VY + (y) * VH / 256)
static int CW = SCR_W, CH = SCR_H;                  /* current drawing target size */
/* the game's own palette (setupScript s_0 / s_1) */
#define COL_TEXT  RGB(0xEA, 0xE3, 0xB2)
#define COL_FRAME RGB(0x7C, 0x74, 0x62)
#define COL_DIM   RGB(0x5A, 0x54, 0x46)

static uint32_t *FB; static int STRIDE;
static char last_log[96];
void host_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof last_log, fmt, ap); va_end(ap);
#ifdef PC_BUILD
    fprintf(stderr, "[log] %s\n", last_log);
#endif
}

/* ------------------------------------------------------------------- font */
static uint8_t *fontdata; static int nglyph; static const uint8_t *fcp; static const uint8_t *fbits;
static int load_font(const char *dir) {
    char path[640]; snprintf(path, sizeof path, "%s/font.bin", dir);
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    fontdata = (uint8_t *)malloc(n);
    if (fread(fontdata, 1, n, f) != (size_t)n) { fclose(f); return -1; }
    fclose(f);
    nglyph = fontdata[0] | (fontdata[1] << 8);
    fcp = fontdata + 2; fbits = fontdata + 2 + nglyph * 2;
    return 0;
}
static int glyph_index(uint32_t cp) {
    int lo = 0, hi = nglyph - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2; uint32_t v = fcp[m * 2] | (fcp[m * 2 + 1] << 8);
        if (v == cp) return m; if (v < cp) lo = m + 1; else hi = m - 1;
    }
    return -1;
}
static uint32_t utf8_next(const char **p) {
    const uint8_t *s = (const uint8_t *)*p; uint32_t c = *s++;
    if (c < 0x80) { }
    else if ((c & 0xE0) == 0xC0 && s[0]) { c = ((c & 0x1F) << 6) | (s[0] & 0x3F); s += 1; }
    else if ((c & 0xF0) == 0xE0 && s[0] && s[1]) { c = ((c & 0x0F) << 12) | ((s[0] & 0x3F) << 6) | (s[1] & 0x3F); s += 2; }
    else { c = '?'; while (*s && (*s & 0xC0) == 0x80) s++; }
    *p = (const char *)s; return c;
}
static uint8_t awidth[128];
static uint8_t cyrwidth[256];          /* Cyrillic text (some jars are Russian translations) */
static int measured_width(int gi) {
    int right = -1;
    if (gi >= 0) for (int r = 0; r < 16; r++) { unsigned bits = (fbits[gi*32 + r*2] << 8) | fbits[gi*32 + r*2 + 1];
        for (int c = 0; c < 16; c++) if (bits & (0x8000u >> c) && c > right) right = c; }
    return right < 0 ? 4 : right + 2;
}
static int cp_width(uint32_t cp) {
    if (cp >= 0x400 && cp < 0x500) return cyrwidth[cp - 0x400] ? cyrwidth[cp - 0x400] : 15;
    return cp < 0x80 ? (awidth[cp] ? awidth[cp] : 8) : 15;
}
static void calc_widths(void) {
    for (uint32_t cp = 32; cp < 128; cp++)
        awidth[cp] = cp == ' ' ? 4 : measured_width(glyph_index(cp));
    for (uint32_t cp = 0x400; cp < 0x500; cp++)
        cyrwidth[cp - 0x400] = glyph_index(cp) >= 0 ? measured_width(glyph_index(cp)) : 0;
}
static void put_px(int x, int y, uint32_t col) { if ((unsigned)x < (unsigned)CW && (unsigned)y < (unsigned)CH) FB[y * STRIDE + x] = col; }
static int draw_glyph(int x, int y, uint32_t cp, uint32_t col) {
    int gi = glyph_index(cp);
    if (gi >= 0) {
        const uint8_t *g = fbits + gi * 32;
        for (int r = 0; r < 16; r++) {
            unsigned bits = (g[r * 2] << 8) | g[r * 2 + 1];
            for (int c = 0; c < 16; c++) if (bits & (0x8000u >> c)) put_px(x + c, y + r, col);
        }
    }
    return cp_width(cp);
}
static int draw_text(int x, int y, const char *s, uint32_t col) {
    while (*s) { uint32_t cp = utf8_next(&s); if (cp == '\n') continue; x += draw_glyph(x, y, cp, col); }
    return x;
}
typedef struct { const char *p; int n; } Line;
static int wrap_text(const char *s, int maxw, Line *out, int maxlines) {
    int n = 0, w = 0; const char *ls = s, *p = s, *lastsp = NULL;
    while (*p && n < maxlines) {
        const char *q = p; uint32_t cp = utf8_next(&q);
        if (cp == '\n') { out[n].p = ls; out[n].n = (int)(p - ls); n++; ls = q; w = 0; p = q; lastsp = NULL; continue; }
        int cw = cp_width(cp);
        if (w + cw > maxw && p > ls) {
            const char *brk = (lastsp && lastsp > ls) ? lastsp : p;
            out[n].p = ls; out[n].n = (int)(brk - ls); n++;
            ls = (brk == lastsp) ? brk + 1 : brk; p = ls; w = 0; lastsp = NULL; continue;
        }
        if (cp == ' ') lastsp = p;
        w += cw; p = q;
    }
    if (n < maxlines && p > ls) { out[n].p = ls; out[n].n = (int)(p - ls); n++; }
    return n;
}
static void draw_line(int x, int y, Line l, uint32_t col) {
    char buf[256]; int n = l.n < 255 ? l.n : 255; memcpy(buf, l.p, n); buf[n] = 0; draw_text(x, y, buf, col);
}

/* -------------------------------------------------------------- drawing */
static void fill(int x, int y, int w, int h, uint32_t c) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) put_px(x + i, y + j, c); }
static void rect(int x0, int y0, int x1, int y1, uint32_t c) {
    for (int x = x0; x <= x1; x++) { put_px(x, y0, c); put_px(x, y1, c); }
    for (int y = y0; y <= y1; y++) { put_px(x0, y, c); put_px(x1, y, c); }
}
static void blit(const Image *im, int dx, int dy, int clipw) {
    for (int y = 0; y < im->h; y++) {
        int sy = dy + y; if ((unsigned)sy >= (unsigned)CH) continue;
        for (int x = 0; x < im->w; x++) {
            int sx = dx + x; if (sx < 0 || sx >= clipw || sx >= CW) continue;
            uint32_t s = im->px[y * im->w + x]; unsigned a = s >> 24; if (!a) continue;
            uint32_t *d = &FB[sy * STRIDE + sx];
            if (a == 255) { *d = s; continue; }
            uint32_t dd = *d; unsigned ia = 255 - a;
            unsigned r = ((s & 255) * a + (dd & 255) * ia) / 255;
            unsigned g = (((s >> 8) & 255) * a + ((dd >> 8) & 255) * ia) / 255;
            unsigned b = (((s >> 16) & 255) * a + ((dd >> 16) & 255) * ia) / 255;
            *d = 0xFF000000u | (b << 16) | (g << 8) | r;
        }
    }
}

/* ------------------------------------------------------------------ state */
enum { M_PLAY, M_SAY, M_OMS, M_INV, M_DEAD, M_CHOICE, M_BAG };
static int choice_sel, bag_sel;
static char settingspath[640];
static void load_settings(void);
static int mode = M_PLAY;
static int cx = 128, cy = 128;
static Item *hover, *oms_item;
static char hover_label[128], hover_kind[16];
static char say_buf[1024]; static Line say_lines[64]; static int say_n, say_page;
static int oms_sel;                      /* 0 up/eye, 1 right/hand, 2 down/mouth, 3 left/item */
static int oms_prop[4];
static const char *inv_names[24]; static int inv_n, inv_sel;
static int init_pending;
static uint32_t now_ms, room_fade_t, room_t0, dead_t0;
static char savepath[640];
static int game_started;
/* intro */
enum { PH_KONAMI, PH_TITLE, PH_START, PH_GAME };
static int phase = PH_KONAMI; static uint32_t phase_t0; static int phase_started;
static int title_sel, title_has_save;
static Image *img_konami, *img_title, *img_wordmark;
#define SAY_LINES 4

static const char *nogame_rooms[] = { "setup", "control", "intro", NULL };
static int is_story_room(const char *r) { for (int i = 0; nogame_rooms[i]; i++) if (!strcmp(r, nogame_rooms[i])) return 1; return 0; }

static void open_say(void) {
    const char *t = game_say_text(); snprintf(say_buf, sizeof say_buf, "%s", t ? t : "");
    say_n = wrap_text(say_buf, VW - 24, say_lines, 64); say_page = 0; mode = M_SAY;
}
static void settle(void) {
    for (int guard = 0; guard < 64; guard++) {
        const char *rq = game_take_room_request();
        if (rq) {
            char name[40]; snprintf(name, sizeof name, "%s", rq);
            if (game_load_room(name) == 0) {
                Room *r = game_room(); for (int i = 0; i < r->nitems; i++) r->items[i].atk_t = 0;
                room_refresh(); game_begin_room_init(); init_pending = 1; hover = NULL;
                room_fade_t = room_t0 = now_ms;
            }
            continue;
        }
        if (game_paused()) break;
        if (init_pending) {
            if (!game_run_room_init()) {
                init_pending = 0;
                if (game_started && !is_story_room(game_room_name())) game_save(savepath);   /* autosave on arrival */
            }
            continue;
        }
        break;
    }
    if (game_paused() && game_pause_kind() == 4) { if (g_choice_asking) { mode = M_CHOICE; choice_sel = 0; } else open_say(); }
    else if (!game_paused() && mode == M_SAY) mode = M_PLAY;
}

int ui_init(const char *dir) {
    if (ink_init(dir) != 0) return -1;
    if (load_font(dir) != 0) host_log("font.bin missing"); else calc_widths();
    if (!ink_file("sh/rom/setup.bin", NULL)) return -2;
    char p[640];
    snprintf(p, sizeof p, "%s/konami.png", dir);   img_konami = ink_load_png(p);
    snprintf(p, sizeof p, "%s/title.png", dir);    img_title = ink_load_png(p);
    snprintf(p, sizeof p, "%s/wordmark.png", dir); img_wordmark = ink_load_png(p);
    snprintf(savepath, sizeof savepath, "%s/save.dat", dir);
    snprintf(settingspath, sizeof settingspath, "%s/settings.dat", dir);
    load_settings();
    return 0;
}

/* ------------------------------------------------------------- helpers */
static int text_width(const char *s) { int w = 0; while (*s) w += cp_width(utf8_next(&s)); return w; }
static void text_shadow(int x, int y, const char *s, uint32_t col) { draw_text(x + 1, y + 1, s, RGB(0, 0, 0)); draw_text(x, y, s, col); }
static void darken_rect(int x0, int y0, int w, int h, unsigned k) {   /* k: 0 black .. 256 unchanged */
    for (int y = y0; y < y0 + h; y++) { if ((unsigned)y >= (unsigned)CH) continue;
        for (int x = x0; x < x0 + w; x++) { if ((unsigned)x >= (unsigned)CW) continue;
            uint32_t c = FB[y * STRIDE + x];
            FB[y * STRIDE + x] = 0xFF000000u | ((((c >> 16) & 255) * k >> 8) << 16) | ((((c >> 8) & 255) * k >> 8) << 8) | ((c & 255) * k >> 8);
        } }
}
static void darken(int x0, int w, unsigned k) { if (k < 256) darken_rect(x0, 0, w, SCR_H, k); }
static void tint_rect(int x0, int y0, int w, int h, uint32_t rgb, unsigned a) {   /* rgb = 0xRRGGBB, a 0..256 */
    unsigned r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255, ia = 256 - a;
    for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) {
        if ((unsigned)x >= (unsigned)CW || (unsigned)y >= (unsigned)CH) continue;
        uint32_t c = FB[y * STRIDE + x];
        unsigned cr = c & 255, cg = (c >> 8) & 255, cb = (c >> 16) & 255;
        FB[y * STRIDE + x] = 0xFF000000u | (((cb * ia + b * a) >> 8) << 16) | (((cg * ia + g * a) >> 8) << 8) | ((cr * ia + r * a) >> 8);
    }
}
static unsigned fade_curve(uint32_t t, uint32_t in, uint32_t hold, uint32_t out) {
    if (t < in) return t * 256 / in;
    if (t < in + hold) return 256;
    if (t < in + hold + out) return (in + hold + out - t) * 256 / out;
    return 0;
}
/* the game's message-box look: dark panel, brown frame, pale text */
static void panel(int x, int y, int w, int h) {
    darken_rect(x, y, w, h, 40);
    rect(x, y, x + w - 1, y + h - 1, COL_FRAME);
    rect(x + 1, y + 1, x + w - 2, y + h - 2, RGB(0, 0, 0));
}
static Image menu_ptr; static int menu_ptr_ok;
static Image *pointer(void) {
    if (menu_ptr_ok) return menu_ptr_ok > 0 ? &menu_ptr : NULL;
    Image *src = ink_image("cursorMenu", 0);
    if (!src) { menu_ptr_ok = -1; return NULL; }
    menu_ptr = *src; menu_ptr.px = (uint32_t *)malloc((size_t)src->w * src->h * 4);
    for (int i = 0; i < src->w * src->h; i++) {
        uint32_t p = src->px[i]; unsigned a = p >> 24, r = p & 255, gg = (p >> 8) & 255, b = (p >> 16) & 255;
        if (!a || (r > 230 && gg > 230 && b > 230)) { menu_ptr.px[i] = 0; continue; }            /* white box -> clear */
        if (gg > 200 && r < 200 && b < 150) { menu_ptr.px[i] = RGB(219, 167, 25); continue; }    /* green -> hand yellow */
        if (r < 40 && gg < 40 && b < 40) { menu_ptr.px[i] = RGB(52, 6, 4); continue; }           /* outline -> hand outline */
        menu_ptr.px[i] = RGB(166, 81, 3);                                                     /* detail -> hand shade */
    }
    menu_ptr_ok = 1; return &menu_ptr;
}
static void draw_pointer(int x, int y) {          /* x,y = left edge, text baseline row */
    Image *p = pointer(); if (p) blit(p, x - p->ox, y + 8 - p->oy, SCR_W); else draw_text(x, y, ">", COL_TEXT);
}
static void draw_gfx(const char *name, int wx, int wy) {          /* world coords, image anchor */
    Image *im = ink_image(name, 0); if (im) blit(im, WX(wx) - im->ox, WY(wy) - im->oy, SCR_W);
}

/* ----------------------------------------------------------- hovering */
static int actionable(Item *it) {
    return item_has(it, P_CLICK) || item_has(it, P_LOOK) || item_has(it, P_TALK) || item_has(it, P_USE) ||
           item_has(it, P_TOUCH) || item_has(it, P_USEITEM) || item_has(it, 15) || item_has(it, 13) || item_has(it, 12) ||
           item_has(it, P_HIT);
}
static void update_hover(void) {
    Room *r = game_room(); Item *old = hover; hover = NULL; hover_label[0] = 0; hover_kind[0] = 0;
    for (int i = r->nitems - 1; i >= 0; i--) {
        Item *it = &r->items[i];
        if (actionable(it) && item_hit(it, cx, cy)) { hover = it; break; }
    }
    if (old != hover) {                                   /* hover-out / hover-in scripts (crosshair etc.) */
        if (old && item_has(old, P_HOVEROUT) && !game_paused()) game_run_prop(old, P_HOVEROUT);
        if (hover && item_has(hover, P_HOVERIN) && !game_paused()) game_run_prop(hover, P_HOVERIN);
    }
    if (!hover) return;
    Val none = { 0 };
    Val l = item_prop(hover, P_LABEL, none);
    if (l.k == V_STR && l.s) snprintf(hover_kind, sizeof hover_kind, "%s", l.s);
    Val v = item_prop(hover, P_NAME, none);
    if (v.k == V_STR && v.s && v.s[0]) snprintf(hover_label, sizeof hover_label, "%s", v.s);
}

/* ----------------------------------------------------------- actions */
/* cursor speed in room pixels per second, independent of the frame rate;
 * the d-pad speeds up while held, the stick is proportional, Square is fast */
static float fcx = 128, fcy = 128; static uint32_t cur_last_ms, dpad_since;
static void move_cursor(const Pad *pad) {
    uint32_t dtm = now_ms - cur_last_ms; cur_last_ms = now_ms;
    if (dtm > 100) dtm = 16;
    float dt = dtm / 1000.0f;
    if ((float)cx != (float)(int)fcx || cy != (int)fcy) { fcx = cx; fcy = cy; }   /* moved elsewhere (room change) */
    int dir = pad->held & (B_LEFT | B_RIGHT | B_UP | B_DOWN);
    if (!dir) dpad_since = now_ms;
    float held = (now_ms - dpad_since) / 1000.0f;
    float sp = 170.0f + (held > 0.25f ? (held - 0.25f) * 500.0f : 0);
    if (sp > 380.0f) sp = 380.0f;
    if (pad->held & B_SQUARE) sp = 520.0f;
    float mx = 0, my = 0;
    if (pad->held & B_LEFT) mx -= 1; if (pad->held & B_RIGHT) mx += 1;
    if (pad->held & B_UP) my -= 1;   if (pad->held & B_DOWN) my += 1;
    sp *= 1.4f;                                        /* screen pixels per second */
    float kx = 256.0f / VW, ky = 256.0f / VH;          /* screen -> room pixels */
    fcx += mx * sp * dt * kx; fcy += my * sp * dt * ky;
    int ax = pad->lx, ay = pad->ly;
    if (abs(ax) > 30) { float f = (abs(ax) - 30) / 97.0f; fcx += (ax > 0 ? 1 : -1) * f * f * 590.0f * kx * dt * ((pad->held & B_SQUARE) ? 1.4f : 1.0f); }
    if (abs(ay) > 30) { float f = (abs(ay) - 30) / 97.0f; fcy += (ay > 0 ? 1 : -1) * f * f * 590.0f * ky * dt * ((pad->held & B_SQUARE) ? 1.4f : 1.0f); }
    if (fcx < 0) fcx = 0; if (fcx > 255) fcx = 255;
    if (fcy < 0) fcy = 0; if (fcy > 255) fcy = 255;
    cx = (int)fcx; cy = (int)fcy;
}
static void run(Item *it, int pid) { if (it && item_has(it, pid)) { game_run_prop(it, pid); settle(); } }
static void say_now(const char *t) {   /* message not coming from a script */
    snprintf(say_buf, sizeof say_buf, "%s", t); say_n = wrap_text(say_buf, VW - 24, say_lines, 64); say_page = 0; mode = M_SAY;
}
static void open_oms(Item *it) {
    static const int hand[5] = { 15, 10, 13, 11, 12 };
    oms_item = it;
    oms_prop[0] = item_has(it, P_LOOK) ? P_LOOK : -1;
    oms_prop[1] = -1; for (int i = 0; i < 5; i++) if (item_has(it, hand[i])) { oms_prop[1] = hand[i]; break; }
    oms_prop[2] = item_has(it, P_MOUTH) ? P_MOUTH : -1;
    oms_prop[3] = 16;                                    /* item: always offered */
    oms_sel = 0; while (oms_sel < 3 && oms_prop[oms_sel] < 0) oms_sel++;
    mode = M_OMS;
}
static void oms_choose(void) {
    int p = oms_prop[oms_sel];
    if (oms_sel == 3) {                                  /* use an inventory item on it */
        inv_n = inv_list(inv_names, 24);
        if (inv_n == 0) { mode = M_PLAY; say_now(ink_lan(22)); return; }
        inv_sel = 0; mode = M_INV; return;
    }
    mode = M_PLAY;
    if (p >= 0) run(oms_item, p);
}
static void inv_choose(void) {
    mode = M_PLAY;
    snprintf(g_used_item, sizeof g_used_item, "%s", inv_names[inv_sel]);
    if (item_has(oms_item, P_USEITEM)) run(oms_item, P_USEITEM);
    else say_now(ink_lan(22));
}
static void fire(void) {
    int ammo = var_int("sys_ammo");
    if (ammo <= 0) return;
    var_set_int("sys_ammo", ammo - 1);
    const char *snd = var_get("sys_gunShotSound");
    if (snd) { char path[96]; snprintf(path, sizeof path, "sh/sfx/mid/%.60s.mid", snd);
               int len; const uint8_t *m = ink_file(path, &len); if (m) { extern void sound_play(const uint8_t *, int, int); sound_play(m, len, 1); } }
    g_flash_color = 0xFFF0C0; g_flash_until = game_now() + 60;
    /* like the original: the shootable item is the one with a "hit" script near the crosshair */
    Room *r = game_room(); Item *target = NULL;
    for (int i = r->nitems - 1; i >= 0 && !target; i--) {
        Item *it = &r->items[i];
        if (!it->visible || !item_has(it, P_HIT)) continue;
        int dx = cx - it->x, dy = cy - it->y;
        if (item_hit(it, cx, cy) || (dx * dx + dy * dy) <= 20 * 20) target = it;
    }
    if (target) run(target, P_HIT);
}
static void key_shortcut(int k) { if (g_actionkey[k][0] && !game_paused()) { game_run_script(g_actionkey[k], P_CLICK); settle(); } }

/* fights: a visible monster starts one (battle state 2); it attacks on a timer;
 * state 1 = monster dying, 0 = no fight */
static Item *monster(void) {
    Room *r = game_room();
    for (int i = 0; i < r->nitems; i++) if (r->items[i].visible && item_has(&r->items[i], P_ATTACK)) return &r->items[i];
    return NULL;
}
static void battle_tick(void) {
    if (game_paused() || mode != M_PLAY) return;
    Item *m = monster();
    int st = var_int("sys_battleState");
    if (!m) {                                              /* fight over: back to the normal cursor */
        if (!strcmp(g_cursor, "haircross") || !strcmp(g_cursor, "jb")) g_cursor[0] = g_cursor_hover[0] = 0;
        return;
    }
    if (st == 0 && var_int("sys_health") > 0) { var_set_int("sys_battleState", 2); st = 2; m->atk_t = 0; }
    if (st != 2) return;
    if (!m->atk_t) {
        Val d = item_prop(m, P_ATKDELAY, (Val){ 0 });
        int ms = d.k == V_INT ? d.i : (d.k == V_STR ? atoi(d.s) : 0);
        if (ms < 1500) ms = 3000;
        m->atk_t = game_now() + (uint32_t)ms;
    } else if (game_now() >= m->atk_t) {
        m->atk_t = 0; game_run_prop(m, P_ATTACK); settle();
    }
}
static int in_fight(void) { return var_int("sys_battleState") == 2 && var_int("inv-invGun") > 0; }

/* ----------------------------------------------------------- drawing */
static int anim_blank;              /* set when the current animation frame is intentionally empty */
static Image *anim_frame(Item *it, int *dx, int *dy) {
    anim_blank = 0;
    int pid = item_has(it, P_ANIM) ? P_ANIM : item_has(it, P_ANIM2) ? P_ANIM2 : -1;
    if (pid < 0) return NULL;
    Val a = item_prop(it, pid, (Val){ 0 });
    if (a.k != V_ARR || a.n < 4) return NULL;
    int nf = a.n / 4; uint32_t total = 0;
    #define FRAME_MS(v) ((v).k == V_INT ? (v).i : ((v).k == V_STR && (v).s ? atoi((v).s) : 200))
    for (int i = 0; i < nf; i++) { int ms = FRAME_MS(a.a[i * 4 + 1]); total += (uint32_t)(ms < 0 ? -ms : ms); }
    if (!total) return NULL;
    uint32_t t = (now_ms - room_t0) % total;
    for (int i = 0; i < nf; i++) {
        int ms = FRAME_MS(a.a[i * 4 + 1]); uint32_t d = (uint32_t)(ms < 0 ? -ms : ms);
        if (t < d || i == nf - 1) {
            Val nm = a.a[i * 4];
            Val vx = a.a[i * 4 + 2], vy = a.a[i * 4 + 3];       /* offsets may come from variables (text) */
            *dx = vx.k == V_INT ? vx.i : (vx.k == V_STR && vx.s ? atoi(vx.s) : 0);
            *dy = vy.k == V_INT ? vy.i : (vy.k == V_STR && vy.s ? atoi(vy.s) : 0);
            if (nm.k == V_STR && nm.s && nm.s[0]) return ink_image_o(nm.s, 0, it->o);
            anim_blank = 1; return NULL;                    /* blank frame: draw nothing */
        }
        t -= d;
    }
    return NULL;
}
static uint32_t world[256 * 256];
static uint32_t scaled[SCR_W * SCR_H];          /* the room scaled to the view, reused while nothing changes */
/* this frame's room contents: what is drawn where */
typedef struct { Image *im; int x, y, w, h; uint32_t col; } DrawOp;
static DrawOp ops[160]; static int nops;
static uint32_t last_sig = 1, cur_sig;
static void build_room_ops(void) {
    Room *r = game_room(); nops = 0;
    for (int i = 0; i < r->nitems && nops < 160; i++) {
        Item *it = &r->items[i];
        if (!it->visible) continue;
        if (it->type == 4) {                          /* coloured rectangle */
            Val c = item_prop(it, 36, (Val){ 0 });
            if (c.k == V_INT) { DrawOp o = { NULL, it->x, it->y, it->w, it->h, RGB((c.i >> 16) & 255, (c.i >> 8) & 255, c.i & 255) }; ops[nops++] = o; }
            continue;
        }
        if (it->type != 1) continue;
        int dx = 0, dy = 0; Image *im = anim_frame(it, &dx, &dy);
        if (!im && anim_blank) continue;
        if (!im) { im = item_current_image(it); dx = dy = 0; }
        if (im) { DrawOp o = { im, it->x + dx - im->ox, it->y + dy - im->oy, 0, 0, 0 }; ops[nops++] = o; }
    }
}
static uint32_t ops_signature(uint32_t extra) {
    uint32_t h = 2166136261u;
    #define MIX(v) do { h ^= (uint32_t)(v); h *= 16777619u; } while (0)
    for (int i = 0; i < nops; i++) { MIX((uintptr_t)ops[i].im); MIX(ops[i].x); MIX(ops[i].y); MIX(ops[i].w); MIX(ops[i].h); MIX(ops[i].col); }
    MIX(extra); MIX(VW); MIX(VH); MIX(nops);
    #undef MIX
    return h | 1;
}
static void draw_room(void) {
    for (int i = 0; i < nops; i++) {
        if (ops[i].im) blit(ops[i].im, ops[i].x, ops[i].y, 256);
        else fill(ops[i].x, ops[i].y, ops[i].w, ops[i].h, ops[i].col);
    }
}
/* bilinear scale of the 256x256 room into the view; column/row weights precomputed per view size */
static uint16_t sx0[SCR_W]; static uint8_t swx[SCR_W]; static uint16_t sy0[SCR_H]; static uint8_t swy[SCR_H];
static int tab_vw, tab_vh;
static void scale_tables(void) {
    if (tab_vw == VW && tab_vh == VH) return;
    tab_vw = VW; tab_vh = VH;
    for (int x = 0; x < VW; x++) {
        int32_t f = (int32_t)(((int64_t)x * 2 + 1) * 256 * 256 / (2 * VW)) - 128;   /* source x * 256, pixel centres */
        if (f < 0) f = 0;
        sx0[x] = (uint16_t)(f >> 8); swx[x] = (uint8_t)(f & 255); if (sx0[x] >= 255) { sx0[x] = 254; swx[x] = 255; }
    }
    for (int y = 0; y < VH; y++) {
        int32_t f = (int32_t)(((int64_t)y * 2 + 1) * 256 * 256 / (2 * VH)) - 128;
        if (f < 0) f = 0;
        sy0[y] = (uint16_t)(f >> 8); swy[y] = (uint8_t)(f & 255); if (sy0[y] >= 255) { sy0[y] = 254; swy[y] = 255; }
    }
}
static void scale_world(void) {
    scale_tables();
    for (int y = 0; y < VH; y++) {
        const uint32_t *r0 = &world[sy0[y] * 256], *r1 = r0 + 256;
        uint32_t wy = swy[y], iwy = 256 - wy, *d = &scaled[y * VW];
        for (int x = 0; x < VW; x++) {
            int x0 = sx0[x]; uint32_t wx = swx[x], iwx = 256 - wx;
            uint32_t a = r0[x0], b = r0[x0 + 1], c = r1[x0], e = r1[x0 + 1];
            uint32_t rb0 = ((a & 0xFF00FF) * iwx + (b & 0xFF00FF) * wx) >> 8 & 0xFF00FF;
            uint32_t g0  = ((a & 0x00FF00) * iwx + (b & 0x00FF00) * wx) >> 8 & 0x00FF00;
            uint32_t rb1 = ((c & 0xFF00FF) * iwx + (e & 0xFF00FF) * wx) >> 8 & 0xFF00FF;
            uint32_t g1  = ((c & 0x00FF00) * iwx + (e & 0x00FF00) * wx) >> 8 & 0x00FF00;
            d[x] = 0xFF000000u | ((rb0 * iwy + rb1 * wy) >> 8 & 0xFF00FF) | ((g0 * iwy + g1 * wy) >> 8 & 0x00FF00);
        }
    }
}
static void present_scaled(void) {               /* copy the scaled room into the frame */
    for (int y = 0; y < VH; y++) memcpy(&FB[(VY + y) * STRIDE + VX], &scaled[y * VW], (size_t)VW * 4);
}
static void set_view(int m) {
    view_mode = m;
    if (m == VM_FIT)       { VW = 272; VH = 272; }
    else if (m == VM_FULL) { VW = 480; VH = 272; }
    else                   { VW = 360; VH = 272; }
    VX = (SCR_W - VW) / 2; VY = (SCR_H - VH) / 2;
}
static uint32_t toast_t; static char toast[40];
static int sound_on = 1;
static void save_settings(void) { FILE *f = fopen(settingspath, "wb"); if (f) { fprintf(f, "%d %d\n", view_mode, sound_on); fclose(f); } }
static void load_settings(void) { FILE *f = fopen(settingspath, "rb"); int m = VM_WIDE, s = 1; if (f) { if (fscanf(f, "%d %d", &m, &s) < 1) m = VM_WIDE; fclose(f); } if (m < 0 || m >= VM_COUNT) m = VM_WIDE; set_view(m); sound_on = s != 0; sound_enable(sound_on); }
static void draw_cursor(void) {
    const char *c;
    if (hover && g_cursor_hover[0]) c = g_cursor_hover;
    else if (g_cursor[0]) c = g_cursor;
    else if (g_gun_drawn || in_fight()) c = "haircross";
    else if (hover) {
        c = !strcmp(hover_kind, "back") ? "cursorBack" : !strcmp(hover_kind, "forward") ? "cursorForward" :
            !strcmp(hover_kind, "left") ? "cursorForwardLeft" : !strcmp(hover_kind, "right") ? "cursorForwardRight" : "cursorPoint";
    } else c = "cursorIdle";
    draw_gfx(c, cx, cy);
}
static void draw_say(void) {
    int n = say_n - say_page * SAY_LINES; if (n > SAY_LINES) n = SAY_LINES; if (n < 1) n = 1;
    int h = n * 18 + 14, x = VX + 4, w = VW - 8, y = VY + VH - 4 - h;
    panel(x, y, w, h);
    for (int i = 0; i < n; i++) {
        int li = say_page * SAY_LINES + i; if (li >= say_n) break;
        draw_line(x + 7, y + 6 + i * 18, say_lines[li], COL_TEXT);
    }
    if ((now_ms / 400) & 1) {                          /* blinking "more" marker, like the original arrow */
        Image *ar = ink_image("arrow_down", 0);
        if (ar) blit(ar, x + w - ar->w - 5, y + h - ar->h - 4, SCR_W);
        else draw_text(x + w - 12, y + h - 18, "v", COL_TEXT);
    }
}
static void draw_oms(void) {
    int ox = oms_item ? cx : 128, oy = oms_item ? cy : 128;
    if (ox < 32) ox = 32; if (ox > 224) ox = 224; if (oy < 32) oy = 32; if (oy > 224) oy = 224;
    static const int sx[4] = { 1, 21, 0, -19 }, sy[4] = { -20, -1, 18, -1 };
    int scx = WX(ox), scy = WY(oy);                    /* ring centre on screen; the ring itself is not scaled */
    Image *m = ink_image("OMS_menu", 0), *sel = ink_image("OMS_selected", 0), *sym = ink_image("OMS_symbols", 0);
    if (m) blit(m, scx - m->ox, scy - m->oy, SCR_W);
    if (sel) blit(sel, scx + sx[oms_sel] - sel->ox, scy + sy[oms_sel] - sel->oy, SCR_W);
    if (sym) blit(sym, scx + 1 - sym->ox, scy - 1 - sym->oy, SCR_W);
    static const char *vn[4] = { "Look", "Hand", "Talk", "Item" };
    char b[160]; snprintf(b, sizeof b, "%s", hover_label[0] ? hover_label : "");
    int tw = text_width(vn[oms_sel]);
    text_shadow(scx - tw / 2, scy + 34, vn[oms_sel], oms_prop[oms_sel] >= 0 || oms_sel == 3 ? COL_TEXT : COL_DIM);
}
static void draw_inv(void) {
    int n = inv_n < 8 ? inv_n : 8, h = n * 18 + 30, w = 176, x = VX + (VW - w) / 2, y = VY + (VH - h) / 2;
    panel(x, y, w, h);
    const char *head = "Use which item?";
    draw_text(x + (w - text_width(head)) / 2, y + 6, head, COL_FRAME);
    int first = inv_sel >= 8 ? inv_sel - 7 : 0;
    for (int i = 0; i < n; i++) {
        int k = first + i;
        const char *nm = script_display_name(inv_names[k]);
        draw_text(x + 22, y + 24 + i * 18, nm, k == inv_sel ? COL_TEXT : COL_DIM);
        if (k == inv_sel) draw_pointer(x + 8, y + 24 + i * 18);
    }
}
static void draw_list_panel(const char *head, const char **rows, int n, int sel) {
    int vis = n < 8 ? n : 8, w = 196, h = vis * 18 + 32;
    int x = VX + (VW - w) / 2, y = VY + (VH - h) / 2;
    panel(x, y, w, h);
    draw_text(x + (w - text_width(head)) / 2, y + 6, head, COL_FRAME);
    int first = sel >= 8 ? sel - 7 : 0;
    for (int i = 0; i < vis; i++) {
        int k = first + i;
        draw_text(x + 26, y + 26 + i * 18, rows[k], k == sel ? COL_TEXT : COL_DIM);
        if (k == sel) draw_pointer(x + 8, y + 26 + i * 18);
    }
}
static void draw_choice(void) {
    const char *rows[8]; for (int i = 0; i < g_choice_n; i++) rows[i] = g_choice_text[i];
    draw_list_panel(g_choice_title[0] ? g_choice_title : "Choose", rows, g_choice_n, choice_sel);
}
static void draw_bag(void) {
    const char *rows[24]; for (int i = 0; i < inv_n; i++) rows[i] = script_display_name(inv_names[i]);
    draw_list_panel("Items", rows, inv_n, bag_sel);
}
static void draw_side(void) {
    int hp = var_int("sys_health"), ammo = var_int("sys_ammo"), gun = var_int("inv-invGun") > 0;
    char ab[24]; snprintf(ab, sizeof ab, "AMMO  %d", ammo);
    if (VX >= 100) {                                   /* margins wide enough */
        draw_text(10, 16, "HEALTH", COL_FRAME);
        for (int i = 0; i < 5; i++) fill(10 + i * 18, 36, 14, 8, i < hp ? RGB(0xB0, 0x20, 0x18) : RGB(0x30, 0x18, 0x14));
        if (gun) draw_text(10, 56, ab, COL_FRAME);
        if (in_fight()) draw_text(10, 76, "X: SHOOT", RGB(0xC0, 0x40, 0x30));
        if (hover_label[0] && mode == M_PLAY) {
            Line l[4]; int n = wrap_text(hover_label, SCR_W - (VX + VW) - 14, l, 4);
            for (int i = 0; i < n; i++) draw_line(VX + VW + 8, 16 + i * 18, l[i], COL_TEXT);
        }
        return;
    }
    /* compact overlay in the view's top corners */
    int bx = VX + 4, by = VY + 4, bw = 5 * 12 + 9, bh = gun ? 36 : 18;
    if (gun) { int tw = text_width(ab) + 12; if (tw > bw) bw = tw; }
    darken_rect(bx, by, bw, bh, 70);
    for (int i = 0; i < 5; i++) fill(bx + 5 + i * 12, by + 6, 9, 6, i < hp ? RGB(0xB0, 0x20, 0x18) : RGB(0x30, 0x18, 0x14));
    if (gun) draw_text(bx + 5, by + 15, ab, in_fight() ? RGB(0xC0, 0x40, 0x30) : COL_FRAME);
    if (hover_label[0] && mode == M_PLAY) {
        int tw = text_width(hover_label); if (tw > VW - 90) tw = VW - 90;
        int nx = VX + VW - tw - 12, ny = VY + 4;
        darken_rect(nx - 4, ny, tw + 10, 20, 70);
        Line l[1]; wrap_text(hover_label, VW - 90, l, 1); draw_line(nx, ny + 2, l[0], COL_TEXT);
    }
}

/* ----------------------------------------------------------- frame */
static void start_game(int cont) {
    game_reset(); game_started = 1; mode = M_PLAY; cx = cy = 128;
    if (cont && game_restore(savepath) == 0) { settle(); return; }
    game_load_room("setup"); room_refresh(); game_begin_room_init(); init_pending = 1;
    room_fade_t = room_t0 = now_ms;
    settle();
}

/* returns 1 while the intro / title owns the screen */
static int intro_frame(const Pad *pad) {
    if (phase == PH_GAME) return 0;
    if (!phase_started) {
        phase_t0 = now_ms; phase_started = 1;
        if (phase == PH_TITLE) { title_has_save = game_save_exists(savepath); title_sel = title_has_save ? 0 : 1; }
    }
    uint32_t t = now_ms - phase_t0;
    for (int y = 0; y < SCR_H; y++) for (int x = 0; x < SCR_W; x++) FB[y * STRIDE + x] = RGB(0, 0, 0);
    if (phase == PH_KONAMI) {
        const uint32_t IN = 700, HOLD = 1800, OUT = 700;
        if (img_konami) blit(img_konami, (SCR_W - img_konami->w) / 2, (SCR_H - img_konami->h) / 2, SCR_W);
        darken(0, SCR_W, fade_curve(t, IN, HOLD, OUT));
        if (t >= IN + HOLD + OUT || (pad->pressed & (B_CROSS | B_START)) || !img_konami) { phase = PH_TITLE; phase_started = 0; }
        return 1;
    }
    if (img_title) blit(img_title, 0, 0, SCR_W);
    else if (img_wordmark) blit(img_wordmark, (SCR_W - img_wordmark->w) / 2, 100, SCR_W);
    if (phase == PH_TITLE) {
        if (t > 900) {
            darken_rect(0, SCR_H - 52, SCR_W, 44, 64);
            if (title_has_save) {
                const char *a = "CONTINUE", *b = "NEW GAME";
                text_shadow((SCR_W - text_width(a)) / 2, SCR_H - 48, a, title_sel == 0 ? COL_TEXT : COL_DIM);
                text_shadow((SCR_W - text_width(b)) / 2, SCR_H - 28, b, title_sel == 1 ? COL_TEXT : COL_DIM);
                if (pad->pressed & (B_UP | B_DOWN)) title_sel ^= 1;
            } else if (((t / 600) & 1) == 0) {
                const char *msg = "PRESS X TO START";
                text_shadow((SCR_W - text_width(msg)) / 2, SCR_H - 38, msg, COL_TEXT);
            }
        }
        darken(0, SCR_W, t < 900 ? t * 256 / 900 : 256);
        if (t > 300 && (pad->pressed & (B_CROSS | B_START))) { phase = PH_START; phase_started = 0; }
    } else {
        darken(0, SCR_W, t < 600 ? (600 - t) * 256 / 600 : 0);
        if (t >= 600) { phase = PH_GAME; start_game(title_has_save && title_sel == 0); }
    }
    return 1;
}

/* ------------------------------------------------------- options menu (START) */
static int menu_open, menu_sel;
enum { MI_RESUME, MI_SAVE, MI_SCREEN, MI_SOUND, MI_TITLE, MI_COUNT };
static void cycle_view(int dir) {
    set_view((view_mode + VM_COUNT + dir) % VM_COUNT); save_settings();
    if (mode == M_SAY) { say_n = wrap_text(say_buf, VW - 24, say_lines, 64); if (say_page * SAY_LINES >= say_n) say_page = 0; }
}
static void show_toast(const char *t) { snprintf(toast, sizeof toast, "%s", t); toast_t = now_ms; }
static void menu_input(const Pad *pad) {
    if (pad->pressed & B_UP)   menu_sel = (menu_sel + MI_COUNT - 1) % MI_COUNT;
    if (pad->pressed & B_DOWN) menu_sel = (menu_sel + 1) % MI_COUNT;
    if (pad->pressed & (B_CIRCLE | B_START)) { menu_open = 0; return; }
    int lr = (pad->pressed & B_LEFT) ? -1 : (pad->pressed & B_RIGHT) ? 1 : 0;
    if (menu_sel == MI_SCREEN && lr) cycle_view(lr);
    if (menu_sel == MI_SOUND && lr) { sound_on = !sound_on; sound_enable(sound_on); save_settings(); }
    if (!(pad->pressed & B_CROSS)) return;
    switch (menu_sel) {
    case MI_RESUME: menu_open = 0; break;
    case MI_SAVE:
        if (is_story_room(game_room_name())) show_toast("You can't save here.");
        else if (game_save(savepath) == 0) { show_toast("Game saved."); menu_open = 0; }
        else show_toast("Could not save!");
        break;
    case MI_SCREEN: cycle_view(1); break;
    case MI_SOUND: sound_on = !sound_on; sound_enable(sound_on); save_settings(); break;
    case MI_TITLE:
        menu_open = 0; sound_stop(); game_started = 0; mode = M_PLAY;
        phase = PH_TITLE; phase_started = 0; break;
    }
}
static void draw_menu(void) {
    static const char *vm[VM_COUNT] = { "Fit", "Wide", "Full" };
    char items[MI_COUNT][40];
    snprintf(items[MI_RESUME], 40, "Resume");
    snprintf(items[MI_SAVE], 40, "Save Game");
    snprintf(items[MI_SCREEN], 40, "Screen: %s", vm[view_mode]);
    snprintf(items[MI_SOUND], 40, "Sound: %s", sound_on ? "On" : "Off");
    snprintf(items[MI_TITLE], 40, "Return to Title");
    int w = 190, h = 40 + MI_COUNT * 22 + 8, x = (SCR_W - w) / 2, y = (SCR_H - h) / 2;
    darken_rect(0, 0, SCR_W, SCR_H, 150);
    panel(x, y, w, h);
    const char *t = "OPTIONS"; draw_text(x + (w - text_width(t)) / 2, y + 10, t, COL_FRAME);
    for (int i = 0; i < MI_COUNT; i++) {
        int iy = y + 40 + i * 22;
        draw_text(x + 30, iy, items[i], i == menu_sel ? COL_TEXT : COL_DIM);
        if (i == menu_sel) {
            draw_pointer(x + 12, iy);
            if (i == MI_SCREEN || i == MI_SOUND) draw_text(x + w - 22, iy, "<>", COL_FRAME);
        }
    }
}

void ui_frame(uint32_t *fb, int stride, const Pad *pad, uint32_t ms) {
    FB = fb; STRIDE = stride; now_ms = ms; CW = SCR_W; CH = SCR_H;
    if (intro_frame(pad)) return;
    static uint32_t frozen_ms, freeze_at; static int was_open;
    if (!menu_open && was_open) frozen_ms += now_ms - freeze_at;     /* time spent in the menu does not count */
    was_open = menu_open;
    if (menu_open) {
        freeze_at = now_ms; menu_input(pad);
        if (phase != PH_GAME) { was_open = 0; return; }
        goto render;                                   /* the press that closed the menu is used up */
    } else if ((pad->pressed & B_START) && mode != M_DEAD) {
        menu_open = 1; menu_sel = 0; freeze_at = now_ms; was_open = 1;
    } else if (pad->pressed & B_SELECT) {
        cycle_view(1);
        static const char *nm[VM_COUNT] = { "Screen: Fit", "Screen: Wide", "Screen: Full" };
        show_toast(nm[view_mode]);
    }
    if (menu_open) goto render;
    game_tick(ms - frozen_ms);
    if (!game_paused() && init_pending) settle();
    if (game_paused() && game_pause_kind() == 4 && mode != M_SAY && mode != M_CHOICE) { if (g_choice_asking) { mode = M_CHOICE; choice_sel = 0; } else open_say(); }
    if (!game_paused() && mode == M_SAY && game_say_text() && !strcmp(say_buf, game_say_text())) mode = M_PLAY;

    /* death: health gone during a fight */
    if (mode != M_DEAD && game_started && g_game_over) { g_game_over = 0; mode = M_DEAD; dead_t0 = now_ms; }

    switch (mode) {
    case M_SAY:
        if (pad->pressed & (B_CROSS | B_CIRCLE)) {
            if ((say_page + 1) * SAY_LINES < say_n) say_page++;
            else { mode = M_PLAY; if (game_paused()) { game_resume(); settle(); } }
        }
        break;
    case M_OMS:
        if (pad->pressed & B_UP) oms_sel = 0;
        if (pad->pressed & B_RIGHT) oms_sel = 1;
        if (pad->pressed & B_DOWN) oms_sel = 2;
        if (pad->pressed & B_LEFT) oms_sel = 3;
        if (pad->pressed & B_CIRCLE) mode = M_PLAY;
        else if (pad->pressed & B_CROSS) oms_choose();
        break;
    case M_INV:
        if (pad->pressed & B_UP) inv_sel = (inv_sel + inv_n - 1) % inv_n;
        if (pad->pressed & B_DOWN) inv_sel = (inv_sel + 1) % inv_n;
        if (pad->pressed & B_CIRCLE) mode = M_PLAY;
        else if (pad->pressed & B_CROSS) inv_choose();
        break;
    case M_CHOICE:
        if (pad->pressed & B_UP) choice_sel = (choice_sel + g_choice_n - 1) % g_choice_n;
        if (pad->pressed & B_DOWN) choice_sel = (choice_sel + 1) % g_choice_n;
        if (pad->pressed & (B_CROSS | B_CIRCLE)) {
            game_answer((pad->pressed & B_CROSS) ? g_choice_val[choice_sel] : 0);
            mode = M_PLAY; game_resume(); settle();
        }
        break;
    case M_BAG:
        if (pad->pressed & B_UP) bag_sel = (bag_sel + inv_n - 1) % inv_n;
        if (pad->pressed & B_DOWN) bag_sel = (bag_sel + 1) % inv_n;
        if (pad->pressed & (B_CIRCLE | B_TRI)) mode = M_PLAY;
        else if (pad->pressed & B_CROSS) {                 /* examine: the map shows its floor choice */
            mode = M_PLAY;
            if (!game_run_script(inv_names[bag_sel], P_LOOK)) {
                if (!game_paused()) say_now(script_display_name(inv_names[bag_sel]));
            }
            settle();
        }
        break;
    case M_DEAD:
        if (now_ms - dead_t0 > 2500 && (pad->pressed & (B_CROSS | B_START))) { phase = PH_TITLE; phase_started = 0; game_started = 0; mode = M_PLAY; return; }
        break;
    default:
        if (!game_paused()) {
            move_cursor(pad);
            room_refresh(); update_hover();
            if (pad->pressed & B_CROSS) {
                if (in_fight()) fire();
                else if (hover) { if (item_has(hover, P_CLICK)) run(hover, P_CLICK); else open_oms(hover); }
            } else if (pad->pressed & B_CIRCLE) {
                Room *rm = game_room(); Val none = { 0 };
                for (int i = 0; i < rm->nitems; i++) {
                    Item *it = &rm->items[i];
                    if (!it->active || !item_has(it, P_CLICK)) continue;
                    Val l = item_prop(it, P_LABEL, none);
                    if (l.k == V_STR && l.s && !strcmp(l.s, "back")) { run(it, P_CLICK); break; }
                }
            }
            else if (pad->pressed & B_L) key_shortcut(2 + 1);    /* phone key 1: draw / holster gun */
            else if (pad->pressed & B_R) key_shortcut(2 + 3);    /* phone key 3: health drink */
            else if (pad->pressed & B_TRI) {                   /* inventory */
                inv_n = inv_list(inv_names, 24);
                if (inv_n > 0) { bag_sel = 0; mode = M_BAG; }
            }
            battle_tick();
        }
        break;
    }
    if (mode == M_PLAY) { room_refresh(); update_hover(); }
render:

    /* ---- render ---- */
    for (int y = 0; y < SCR_H; y++) {
        uint32_t *row = &FB[y * STRIDE];
        if (y < VY || y >= VY + VH) { for (int x = 0; x < SCR_W; x++) row[x] = 0xFF000000u; continue; }
        for (int x = 0; x < VX; x++) row[x] = 0xFF000000u;
        for (int x = VX + VW; x < SCR_W; x++) row[x] = 0xFF000000u;
    }
    {   /* rebuild and rescale the room only when something in it changed */
        build_room_ops();
        unsigned fade = now_ms - room_fade_t < 350 ? (now_ms - room_fade_t) * 256 / 350 : 256;
        uint32_t flash = g_flash_until > game_now() ? (g_flash_color | 0x1000000u) : 0;
        cur_sig = ops_signature(fade * 7919u ^ flash);
        if (cur_sig != last_sig) {
            uint32_t *sfb = FB; int sst = STRIDE;
            FB = world; STRIDE = 256; CW = 256; CH = 256;
            for (int i = 0; i < 256 * 256; i++) world[i] = RGB(0, 0, 0);
            draw_room();
            if (flash) tint_rect(0, 0, 256, 256, g_flash_color & 0xFFFFFF, 110);
            if (fade < 256) darken_rect(0, 0, 256, 256, fade);
            FB = sfb; STRIDE = sst; CW = SCR_W; CH = SCR_H;
            scale_world();
            last_sig = cur_sig;
        }
        present_scaled();
    }
    if (mode == M_PLAY && !game_paused()) draw_cursor();
    if (mode == M_OMS) draw_oms();
    if (mode == M_INV) draw_inv();
    if (mode == M_CHOICE) draw_choice();
    if (mode == M_BAG) draw_bag();
    if (mode == M_SAY) draw_say();
    if (!is_story_room(game_room_name())) draw_side();
    if (mode == M_DEAD) {
        uint32_t t = now_ms - dead_t0;
        tint_rect(0, 0, SCR_W, SCR_H, 0x600000, t < 1500 ? t * 200 / 1500 : 200);
        if (t > 1000) { const char *m = "YOU ARE DEAD"; text_shadow((SCR_W - text_width(m)) / 2, SCR_H / 2 - 8, m, RGB(0xD0, 0x30, 0x20)); }
    }
    if (menu_open) draw_menu();
    if (now_ms - toast_t < 1500 && toast[0]) {
        int tw = text_width(toast); darken_rect((SCR_W - tw) / 2 - 8, SCR_H / 2 - 14, tw + 16, 26, 50);
        draw_text((SCR_W - tw) / 2, SCR_H / 2 - 9, toast, COL_TEXT);
    }
    if (last_log[0]) draw_text(2, SCR_H - 18, last_log, RGB(255, 90, 90));
}

#ifdef PC_BUILD
void ui_debug_goto(const char *room) { game_goto(room, 0); settle(); mode = M_PLAY; }
#endif
