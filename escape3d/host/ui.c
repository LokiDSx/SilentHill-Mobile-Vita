/* Menus and controls: the original's Android screens (logo, title, stage select, settings, help,
 * pause, game over, results) rebuilt with its own pictures, and the PSP buttons turned into the
 * touches and tilts the game expects. Everything is laid out for the PSP's wide screen. */
#include "host.h"
#include "platform.h"
#include "gles.h"
#include "app.h"
#include "ui.h"
#include "ui2d.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

enum { S_LOGO, S_TITLE, S_MENU, S_LOADING, S_GAME, S_PAUSE, S_PSET, S_CONFIRM, S_GAMEOVER, S_RESULT, S_FATAL };
enum { TAB_PLAY, TAB_SETTINGS, TAB_HELP, TAB_ABOUT };
int ui_state = S_LOGO;
int ui_motion_calib;
static int t_state, tab, sel, ptype, help_page, confirm_from, menu_ready, on_tabs = 1;
static UiImg *im_ci, *im_title, *im_logo, *im_copy, *im_tabs[4][2], *im_gameover, *im_result;
static UiImg *im_onoff[2][2], *im_normrev[2][2], *im_chars[3][2];
static char fatal_text[200];

enum { L_UP = 1, L_DOWN = 2, L_LEFT = 4, L_RIGHT = 8 };
static uint32_t ldir(uint32_t b) {
    uint32_t r = 0;
    if (b & P_UP) r |= L_UP; if (b & P_DOWN) r |= L_DOWN; if (b & P_LEFT) r |= L_LEFT; if (b & P_RIGHT) r |= L_RIGHT;
    return r;
}

void ui_init(void) {}
/* the menu pictures are not needed during play: give their memory to the game */
static void free_images(void) {
    UiImg **all[] = { &im_ci, &im_title, &im_logo, &im_copy, &im_gameover, &im_result };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) { ui_free(*all[i]); *all[i] = NULL; }
    for (int i = 0; i < 4; i++) for (int k = 0; k < 2; k++) { ui_free(im_tabs[i][k]); im_tabs[i][k] = NULL; }
    for (int k = 0; k < 2; k++) { for (int i = 0; i < 2; i++) { ui_free(im_onoff[i][k]); ui_free(im_normrev[i][k]); im_onoff[i][k] = im_normrev[i][k] = NULL; }
                                  for (int i = 0; i < 3; i++) { ui_free(im_chars[i][k]); im_chars[i][k] = NULL; } }
}
static int in_game_state(void);
static void load_images(void) {
    if (in_game_state()) {   /* only the small pictures the in-game screens use */
        if (!im_gameover) { im_gameover = ui_img("gameover.png"); im_result = ui_img("result.png");
            const char *on[2] = { "on", "off" }, *nr[2] = { "normal", "reverse" };
            for (int k = 0; k < 2; k++) for (int i = 0; i < 2; i++) { char n[64]; snprintf(n, sizeof n, "%s_0%d.png", on[i], k); im_onoff[i][k] = ui_img(n);
                snprintf(n, sizeof n, "%s_0%d.png", nr[i], k); im_normrev[i][k] = ui_img(n); } }
        return;
    }
    if (im_title) return;
    im_ci = ui_img("ci.png"); im_title = ui_img("title.jpg"); im_logo = ui_img("titlelogo.png"); im_copy = ui_img("copyright.png");
    const char *tn[4] = { "menu_play", "menu_settings", "menu_help", "menu_about" };
    for (int i = 0; i < 4; i++) for (int k = 0; k < 2; k++) { char n[64]; snprintf(n, sizeof n, "%s%d.png", tn[i], k + 1); im_tabs[i][k] = ui_img(n); }
    im_gameover = ui_img("gameover.png"); im_result = ui_img("result.png");
    const char *on[2] = { "on", "off" }, *nr[2] = { "normal", "reverse" }, *ch[3] = { "man", "alien", "dog" };
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < 2; i++) { char n[64]; snprintf(n, sizeof n, "%s_0%d.png", on[i], k); im_onoff[i][k] = ui_img(n);
                                      snprintf(n, sizeof n, "%s_0%d.png", nr[i], k); im_normrev[i][k] = ui_img(n); }
        for (int i = 0; i < 3; i++) { char n[64]; snprintf(n, sizeof n, "%s_0%d.png", ch[i], k); im_chars[i][k] = ui_img(n); }
    }
}

/* text cache */
typedef struct { char s[96]; int size; uint32_t col; UiImg *im; int used; } TextEnt;
static TextEnt tcache[96]; static int tframe;
static UiImg *txt(const char *s, int size, uint32_t col) {
    for (int i = 0; i < 96; i++) if (tcache[i].im && tcache[i].size == size && tcache[i].col == col && !strcmp(tcache[i].s, s)) { tcache[i].used = tframe; return tcache[i].im; }
    int k = 0; for (int i = 1; i < 96; i++) if (!tcache[i].im || tcache[i].used < tcache[k].used) k = i;
    if (tcache[k].im) ui_free(tcache[k].im);
    snprintf(tcache[k].s, sizeof tcache[k].s, "%s", s); tcache[k].size = size; tcache[k].col = col; tcache[k].used = tframe;
    tcache[k].im = ui_text(s, (float)size, col);
    return tcache[k].im;
}
#define WHITE 0xFFFFFF
#define GREY 0x9A9A9A
#define RED 0x2020E0
#define DIM 0x707070
static void label(const char *s, int size, uint32_t col, float x, float y, int center) {
    UiImg *im = txt(s, size, col); if (!im) return;
    ui_draw(im, center ? x - im->w / 2.0f : x, y, (float)im->w, (float)im->h, 1);
}

/* ---------------------------------------------------------------- sound helpers */
enum { SID_CURSOR = 0, SID_BGM_TITLE = 68 };
static void click(void) { snd_play2d(SID_CURSOR); }

/* ---------------------------------------------------------------- game input */
static int dragging, firing; static float drag_x, drag_y;
static float aim_x, aim_y;
static uint32_t hold_wait;   /* buttons still held from a menu: ignored until released */
static void game_input(const UiPad *p) {
    hold_wait &= p->held;
    UiPad q = *p;
    q.held &= ~hold_wait; q.pressed &= ~hold_wait;
    p = &q;
    uint32_t d = ldir(p->held);
    /* fire: a touch on the crosshair while X is held; steel pipe: Square holds the gauge on the right */
    int nob = app_out_of_bullets();
    int fire = (p->held & P_CROSS) != 0 && !nob, pipe = !fire && nob && (p->held & (P_SQUARE | P_CROSS)) != 0;
    static float fx, fy;
    if ((fire || pipe) && !firing) {
        if (dragging) { app_touch(1, drag_x, drag_y); dragging = 0; }
        fx = fire ? 160 : 304; fy = fire ? 266 : 360; app_touch(0, fx, fy); firing = 1;
    } else if (!fire && !pipe && firing) { app_touch(1, fx, fy); firing = 0; }
    /* moving and turning: a drag from below the crosshair */
    if (!firing) {
        if (d) {
            float ox = 160, oy = 400, dx = (d & L_LEFT) ? -70.0f : (d & L_RIGHT) ? 70.0f : 0, dy = (d & L_UP) ? -70.0f : (d & L_DOWN) ? 70.0f : 0;
            if (!dragging) { app_touch(0, ox, oy); dragging = 1; drag_x = ox; drag_y = oy; }
            else { drag_x = ox + dx; drag_y = oy + dy; app_touch(2, drag_x, drag_y); }
        } else if (dragging) { app_touch(1, drag_x, drag_y); dragging = 0; }
    }
    /* one-shot buttons: map (pause), heart (re-centre aim), cylinder (reload) */
    if (!dragging && !firing) {
        if (p->pressed & P_START) { app_touch(0, 300, 30); app_touch(1, 300, 30); }
        if (p->pressed & P_L) { app_touch(0, 160, 30); app_touch(1, 160, 30); aim_x = aim_y = 0; ui_motion_calib = 1; }
        if (p->pressed & P_R) { app_touch(0, 296, 505); app_touch(1, 296, 505); }
    }
    /* aiming: the analog stick tilts the "phone"; with motion input the real tilt of the console
     * does the same as on the phone, and the stick still works for fine aiming */
    float sx = p->lx / 128.0f, sy = -p->ly / 128.0f;
    if (fabsf(sx) < 0.2f) sx = 0; if (fabsf(sy) < 0.2f) sy = 0;
    if (p->motion && !sx && !sy) { app_accel(p->mx, p->my, p->mz); return; }
    aim_x = sx; aim_y = sy;
    /* gravity as a phone held at 45 degrees would feel it, turned by the stick */
    float yaw = -aim_x * 0.45f, pitch = -aim_y * 0.45f, b = 0.7854f + pitch;
    float gx = sinf(yaw) * cosf(b), gy = -sinf(b), gz = -cosf(yaw) * cosf(b);
    app_accel(gx, gy, gz);
}
static void release_touches(void) {
    if (dragging) { app_touch(1, drag_x, drag_y); dragging = 0; }
    if (firing) { app_touch(1, 160, 266); app_touch(1, 304, 360); firing = 0; }
}

/* ---------------------------------------------------------------- screens */
static void panel(float x, float y, float w, float h) { ui_fill(x, y, w, h, 0, 0, 0, 0.72f); ui_fill(x, y, w, 1, 0.5f, 0.1f, 0.1f, 1); ui_fill(x, y + h - 1, w, 1, 0.5f, 0.1f, 0.1f, 1); }
/* the portrait title picture on the right of the wide screen, fading into black on its left */
static void title_bg(float a) {
    ui_fill(0, 0, 480, 272, 0, 0, 0, 1);
    ui_draw(im_title, 480 - 181, 0, 181, 272, a);
    for (int i = 0; i < 24; i++) ui_fill(480 - 181 + i * 2, 0, 2, 272, 0, 0, 0, a * (1 - i / 24.0f));
}

static int clear_stage(void) { int c = gf_get(GF_CLEARSTAGE); return c < 0 ? 0 : c; }
/* stage list for the chosen character: entries are stage numbers, 10 = tutorial */
static int stage_list(int *out) {
    int c = clear_stage(), n = 0;
    if (ptype == 0) out[n++] = 10;
    for (int s = 0; s < 10; s++) if (s == 0 && ptype == 0 ? 1 : c >= ptype * 10 + s) out[n++] = s;
    return n;
}
static int chars_unlocked(void) { int c = clear_stage(); return c >= 19 ? 3 : c >= 9 ? 2 : 1; }

static void start_game(int stage) {
    release_touches();
    gf_set(GF_INTITLE, 0);
    ui_state = S_LOADING; t_state = 0;
    menu_ready = stage;
}

static void draw_settings(float px, float py) {
    const char *rows[3] = { "Sound", "Up/Down", "Left/Right" };
    int vals[3] = { gf_get(GF_SOUND) != 0, gf_get(GF_CAM_UD) != 0, gf_get(GF_CAM_LR) != 0 };
    label("Settings", 16, WHITE, px + 150, py + 6, 1);
    if (sel > 2) sel = 2;
    for (int i = 0; i < 3; i++) {
        float y = py + 32 + i * 34;
        if (i == sel && !on_tabs) ui_fill(px + 8, y - 4, 284, 32, 0.55f, 0.08f, 0.08f, 0.6f);
        label(rows[i], 14, i == sel && !on_tabs ? WHITE : GREY, px + 20, y + 5, 0);
        if (i == 0) { ui_draw(im_onoff[0][vals[0]], px + 140, y, 60, 26, 1); ui_draw(im_onoff[1][!vals[0]], px + 210, y, 60, 26, 1); }
        else { /* this port's "Normal" is the game's inverted setting, which suits the PSP stick */
            ui_draw(im_normrev[0][vals[i]], px + 140, y, 60, 26, 1); ui_draw(im_normrev[1][!vals[i]], px + 210, y, 60, 26, 1); }
    }
}

static void draw_menu(void) {
    title_bg(0.5f);
    ui_draw(im_logo, 14, 4, 190, 70, 1);
    /* the four tabs along the bottom: pick one with left/right and X */
    for (int i = 0; i < 4; i++) {
        float x = 12 + i * 58, y = 222;
        if (tab == i) ui_fill(x - 3, y - 3, 54, 50, on_tabs ? 0.85f : 0.45f, 0.1f, 0.1f, 1);
        ui_draw(im_tabs[i][tab == i ? 0 : 1], x, y, 48, 44, 1);
    }
    label(on_tabs ? "left/right: choose   X: open" : "O: back to the tabs", 11, DIM, 250, 252, 0);
    float px = 10, py = 78; panel(px, py, 300, 138);
    if (tab == TAB_PLAY) {
        int list[12], n = stage_list(list);
        if (sel >= n) sel = n - 1;
        int show = chars_unlocked() > 1 ? 3 : 4, first = sel >= show ? sel - show + 1 : 0;
        label("Stage Select", 16, WHITE, px + 150, py + 6, 1);
        for (int i = first; i < n && i < first + show; i++) {
            char s[32]; if (list[i] == 10) strcpy(s, "Tutorial"); else snprintf(s, sizeof s, "Stage %d", list[i] + 1);
            float y = py + 32 + (i - first) * 24;
            if (i == sel && !on_tabs) ui_fill(px + 70, y - 2, 160, 22, 0.55f, 0.08f, 0.08f, 0.8f);
            label(s, 14, i == sel && !on_tabs ? WHITE : GREY, px + 150, y, 1);
        }
        if (first > 0) label("^", 12, DIM, px + 270, py + 32, 1);
        if (first + show < n) label("v", 12, DIM, px + 270, py + 100, 1);
        if (chars_unlocked() > 1) {
            label("Character :", 12, GREY, px + 14, py + 112, 0);
            for (int i = 0; i < chars_unlocked(); i++) ui_draw(im_chars[i][ptype == i], px + 100 + i * 64, py + 108, 58, 24, 1);
        }
    } else if (tab == TAB_SETTINGS) {
        draw_settings(px, py);
    } else if (tab == TAB_HELP) {
        char key[32]; snprintf(key, sizeof key, "helpText%d", help_page + 1);
        int n = 0; const char *const *t = plat_text_lines(key, &n);
        /* long pages go in two columns */
        int col = n > 10 ? (n + 1) / 2 : n;
        for (int i = 0; i < n && i < 20; i++) label(t[i][0] ? t[i] : " ", 10, WHITE, px + 8 + (i >= col ? 150 : 0), py + 6 + (i % col) * 12, 0);
        char pg[32]; snprintf(pg, sizeof pg, "< page %d / 8 >", help_page + 1);
        label(pg, 10, DIM, px + 150, py + 124, 1);
    } else {
        const char *ab[] = { "SILENT HILL: The Escape", "(C) 2010 Konami Digital Entertainment", "", "Unofficial PSP port.",
                             "Not made by, affiliated with or", "endorsed by Konami.", "" };
        for (int i = 0; i < 7; i++) label(ab[i][0] ? ab[i] : " ", 12, i < 2 ? WHITE : GREY, px + 150, py + 10 + i * 17, 1);
    }
}

static void change_setting(void) {
    int k = sel == 0 ? GF_SOUND : sel == 1 ? GF_CAM_UD : GF_CAM_LR;
    int v = !gf_get(k); gf_set(k, v);
    if (k == GF_SOUND) { snd_master(v ? 1.0f : 0.0f); plat_pref_set("SaveSoundOn", v); }
    else plat_pref_set(k == GF_CAM_UD ? "SaveControlUpdown" : "SaveControlLeftRight", v);
    click();
}

static void menu_input(const UiPad *p) {
    uint32_t d = ldir(p->pressed);
    if (p->pressed & P_L) { tab = (tab + 3) % 4; sel = 0; on_tabs = 1; click(); return; }
    if (p->pressed & P_R) { tab = (tab + 1) % 4; sel = 0; on_tabs = 1; click(); return; }
    if (on_tabs) {
        if (d & L_LEFT) { tab = (tab + 3) % 4; sel = 0; click(); }
        if (d & L_RIGHT) { tab = (tab + 1) % 4; sel = 0; click(); }
        if ((p->pressed & P_CROSS) || (d & L_UP)) { if (tab != TAB_ABOUT) { on_tabs = 0; sel = 0; } click(); }
        if (p->pressed & P_CIRCLE) { ui_state = S_TITLE; t_state = 20; click(); }
        return;
    }
    if (p->pressed & P_CIRCLE) { on_tabs = 1; click(); return; }
    if (tab == TAB_PLAY) {
        int list[12], n = stage_list(list);
        if (d & L_UP) { if (sel > 0) sel--; click(); }
        if (d & L_DOWN) { if (sel < n - 1) sel++; else on_tabs = 1; click(); }
        if (d & (L_LEFT | L_RIGHT)) {
            int m = chars_unlocked();
            if (m > 1) { ptype = (ptype + (d & L_RIGHT ? 1 : m - 1)) % m; sel = 0; click(); }
        }
        if (p->pressed & P_CROSS) { click(); start_game(list[sel]); }
    } else if (tab == TAB_SETTINGS) {
        if (d & L_UP) { if (sel > 0) sel--; click(); }
        if (d & L_DOWN) { if (sel < 2) sel++; else on_tabs = 1; click(); }
        if ((d & (L_LEFT | L_RIGHT)) || (p->pressed & P_CROSS)) change_setting();
    } else if (tab == TAB_HELP) {
        if (d & L_RIGHT) { help_page = (help_page + 1) % 8; click(); }
        if (d & L_LEFT) { help_page = (help_page + 7) % 8; click(); }
        if (d & L_DOWN) { on_tabs = 1; click(); }
    }
}

/* in-game menus: a small list over the running game */
static void list_menu(const char *title, const char *const *items, int n, int cur) {
    float h = 44 + n * 30, y0 = 136 - h / 2;
    panel(110, y0, 260, h);
    label(title, 16, WHITE, 240, y0 + 8, 1);
    for (int i = 0; i < n; i++) {
        float y = y0 + 38 + i * 30;
        if (i == cur) ui_fill(140, y - 3, 200, 26, 0.55f, 0.08f, 0.08f, 0.8f);
        label(items[i], 14, i == cur ? WHITE : GREY, 240, y, 1);
    }
}

static void go_title(void) {
    release_touches();
    free_images();
    app_return_title();
    ui_state = S_TITLE; t_state = 0; tab = 0; sel = 0; on_tabs = 1;
    snd_play2d(SID_BGM_TITLE);
}

static int in_game_state(void) { return ui_state >= S_GAME && ui_state <= S_RESULT; }
void ui_fatal(const char *msg) { snprintf(fatal_text, sizeof fatal_text, "%s", msg); ui_state = S_FATAL; }

void ui_frame(const UiPad *p) {
    tframe++; t_state++;
    be_frame_begin();
    load_images();
    switch (ui_state) {
    case S_LOGO: {
        float a = t_state < 15 ? t_state / 15.0f : t_state > 45 ? (60 - t_state) / 15.0f : 1;
        ui_fill(0, 0, 480, 272, 1, 1, 1, 1);
        if (im_ci) ui_draw(im_ci, 240 - im_ci->w / 2.0f, 136 - im_ci->h / 2.0f, (float)im_ci->w, (float)im_ci->h, a < 0 ? 0 : a);
        if (t_state >= 60 || (p->pressed & P_CROSS && t_state > 10)) { ui_state = S_TITLE; t_state = 0; snd_play2d(SID_BGM_TITLE); gf_set(GF_INTITLE, 1); }
        break;
    }
    case S_TITLE: {
        float a = t_state < 36 ? t_state / 36.0f : 1;
        title_bg(a);
        ui_draw(im_logo, 10, 30, 290, 107, a);
        ui_draw(im_copy, 10, 246, 230, 20, a);
        if (t_state > 36 && (t_state / 8) % 2 == 0) label("Press X", 24, RED, 155, 170, 1);
        if (t_state > 20 && (p->pressed & (P_CROSS | P_START))) {
            click(); app_reset_muteki(); gf_set(GF_ACCEPTING, 1);
            ui_state = S_MENU; t_state = 0; tab = 0; sel = 0; on_tabs = 1;
        }
        break;
    }
    case S_MENU:
        menu_input(p);
        if (ui_state == S_MENU) draw_menu();
        break;
    case S_LOADING:
        ui_fill(0, 0, 480, 272, 0, 0, 0, 1);
        label("Loading...", 18, GREY, 240, 124, 1);
        if (t_state >= 2) {
            int st = menu_ready;
            { extern uint32_t mem_free(void); host_log("starting stage %d, used %u", st, mem_free()); }
            free_images();
            app_start_stage(st, st == 10 ? 0 : ptype, st == 10, 0);
            { extern uint32_t mem_free(void); host_log("stage started, used %u", mem_free()); }
            hold_wait = p->held; ui_motion_calib = 1;
            ui_state = S_GAME; t_state = 0;
        }
        break;
    case S_GAME: case S_PAUSE: case S_PSET: case S_CONFIRM: case S_GAMEOVER: case S_RESULT: {
        if (ui_state == S_GAME) game_input(p);
        if (t_state < 4) { extern uint32_t mem_free(void); extern size_t jni_live_bytes; extern int jni_live_objs; host_log("game tick %d at %u ms, used %u, jni %u bytes %d objs", t_state, host_time_ms(), mem_free(), (unsigned)jni_live_bytes, jni_live_objs); }
        app_frame();
        be_game_frame();
        int ev = app_take_ui_event();
        if (ev != UI_TITLE && ui_state != S_GAME) ev = 0;     /* the game repeats the request while its menu is up */
        if (ev == UI_PAUSE) { release_touches(); ui_state = S_PAUSE; sel = 0; snd_attr_volume(2, 0); click(); }
        else if (ev == UI_GAMEOVER) { release_touches(); ui_state = S_GAMEOVER; sel = 0; snd_attr_volume(2, 0); click(); }
        else if (ev == UI_RESULT) { release_touches(); ui_state = S_RESULT; t_state = 0; snd_attr_volume(2, 0); click(); }
        else if (ev == UI_TITLE) { go_title(); }
        uint32_t pr = ev ? 0 : p->pressed;   /* not the press that opened this screen */
        uint32_t d = ldir(pr);
        if (ui_state == S_PAUSE) {
            static const char *const it[3] = { "Resume", "Settings", "Back to title" };
            list_menu("Pause", it, 3, sel);
            if (d & L_UP) { sel = (sel + 2) % 3; click(); }
            if (d & L_DOWN) { sel = (sel + 1) % 3; click(); }
            if ((pr & (P_CROSS | P_START)) && sel == 0 || (pr & P_CIRCLE)) { click(); snd_attr_volume(2, 1); app_restart(); hold_wait = p->held; ui_motion_calib = 1; ui_state = S_GAME; }
            else if ((pr & P_CROSS) && sel == 1) { click(); ui_state = S_PSET; sel = 0; tab = TAB_SETTINGS; }
            else if ((pr & P_CROSS) && sel == 2) { click(); ui_state = S_CONFIRM; confirm_from = S_PAUSE; sel = 1; }
        } else if (ui_state == S_PSET) {
            on_tabs = 0;
            if (d & L_UP) { if (sel > 0) sel--; click(); }
            if (d & L_DOWN) { if (sel < 2) sel++; click(); }
            if ((d & (L_LEFT | L_RIGHT)) || (pr & P_CROSS)) change_setting();
            panel(90, 60, 300, 160);
            draw_settings(90, 60);
            label("O: done", 11, DIM, 240, 204, 1);
            if (pr & P_CIRCLE) { click(); ui_state = S_PAUSE; sel = 1; }
        } else if (ui_state == S_CONFIRM) {
            static const char *const it[2] = { "Yes", "No" };
            list_menu("Return to the Title Screen?", it, 2, sel);
            if (d & (L_UP | L_DOWN)) { sel ^= 1; click(); }
            if ((pr & P_CROSS) && sel == 0) { click(); go_title(); }
            if (((pr & P_CROSS) && sel == 1) || (pr & P_CIRCLE)) { click(); ui_state = confirm_from; sel = confirm_from == S_PAUSE ? 2 : 1; }
        } else if (ui_state == S_GAMEOVER) {
            static const char *const it[2] = { "Retry", "Go to title" };
            if (im_gameover) ui_draw(im_gameover, 144, 20, 192, 64, 1);
            list_menu("", it, 2, sel);
            if (d & (L_UP | L_DOWN)) { sel ^= 1; click(); }
            if ((pr & P_CROSS) && sel == 0) { click(); snd_attr_volume(2, 1); app_retry(1); hold_wait = p->held; ui_motion_calib = 1; ui_state = S_GAME; }
            else if ((pr & P_CROSS) && sel == 1) { click(); ui_state = S_CONFIRM; confirm_from = S_GAMEOVER; sel = 1; }
        } else if (ui_state == S_RESULT) {
            ui_fill(0, 0, 480, 272, 0, 0, 0, 0.6f);
            if (im_result) ui_draw(im_result, 480 - 181, 0, 181, 272, 0.5f);
            panel(30, 16, 300, 240);
            int pt = gf_get(GF_PLAYTIME), st = gf_get(GF_STAGENUM) + 1;
            const char *rk[5] = { "D", "C", "B", "A", "S" };
            char s[64];
            snprintf(s, sizeof s, "Stage %d Result", st); label(s, 18, WHITE, 180, 24, 1);
            if (pt / 60 > 0) snprintf(s, sizeof s, "%d m %d s", pt / 60, pt % 60); else snprintf(s, sizeof s, "%d s", pt % 60);
            const char *names[4] = { "Time :", "Enemies :", "Accuracy :", "Distance :" };
            char vals[4][32];
            snprintf(vals[0], 32, "%s", s); snprintf(vals[1], 32, "%d", gf_get(GF_KILLED));
            snprintf(vals[2], 32, "%d%%", gf_get(GF_HITPER)); snprintf(vals[3], 32, "%d m", gf_get(GF_MOVEDIST));
            for (int i = 0; i < 4; i++) {
                int r = gf_get(GF_RANK0 + i); if (r < 0 || r > 4) r = 0;
                label(names[i], 14, GREY, 50, 60 + i * 30, 0); label(vals[i], 14, WHITE, 160, 60 + i * 30, 0); label(rk[r], 16, RED, 280, 58 + i * 30, 0);
            }
            int r = gf_get(GF_RANK4); if (r < 0 || r > 4) r = 0;
            label("Rank :", 16, WHITE, 50, 186, 0); label(rk[r], 28, RED, 160, 180, 0);
            if (t_state > 20 && (t_state / 8) % 2 == 0) label("Press X", 14, GREY, 180, 230, 1);
            if (t_state > 20 && (pr & P_CROSS)) { click(); snd_attr_volume(2, 1); app_next_stage(); hold_wait = p->held; ui_motion_calib = 1; ui_state = S_GAME; }
        }
        break;
    }
    case S_FATAL:
        ui_fill(0, 0, 480, 272, 0, 0, 0, 1);
        label(fatal_text, 12, WHITE, 240, 128, 1);
        break;
    }
    be_frame_end();
}
