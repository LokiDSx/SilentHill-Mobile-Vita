#include "ink.h"
#include "sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

/* ------------------------------------------------------------------ reader */
typedef struct { const uint8_t *b; int p, n, err; } Rd;
static int rd8(Rd *r)  { if (r->p >= r->n) { r->err = 1; return 0; } return r->b[r->p++]; }
static int rd16(Rd *r) { int a = rd8(r); int b = rd8(r); return (a << 8) | b; }
static int rds16(Rd *r){ int v = rd16(r); return v & 0x8000 ? v - 65536 : v; }
static char *rdutf(Rd *r) {
    int n = rd16(r);
    if (r->p + n > r->n) { r->err = 1; n = 0; }
    char *s = (char *)malloc(n + 1); memcpy(s, r->b + r->p, n); s[n] = 0; r->p += n; return s;
}

/* -------------------------------------------------------------- data store */
typedef struct { char *name; const uint8_t *p; int len; } Ent;
static Ent *ents; static int nents, ecap;
static int *htab; static int hsz;
static char **lan; static int nlan;

static uint32_t hstr(const char *s) { uint32_t h = 5381; while (*s) h = h * 33 + (uint8_t)*s++; return h; }
static uint8_t *read_all(const char *path, int *len) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = (uint8_t *)malloc(n + 1);
    if (fread(b, 1, n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f); b[n] = 0; if (len) *len = (int)n; return b;
}

int ink_init(const char *dir) {
    for (int c = 0; c < 36; c++) {
        char path[640];
        snprintf(path, sizeof path, "%s/chunks/%c.bin", dir, c < 10 ? '0' + c : 'a' + c - 10);
        int len; uint8_t *b = read_all(path, &len);
        if (!b) break;
        Rd r = { b, 0, len, 0 };
        int cnt = rd8(&r);
        for (int i = 0; i < cnt && !r.err; i++) {
            int nl = rd8(&r); if (r.p + nl > len) break;
            char *name = (char *)malloc(nl + 1); memcpy(name, b + r.p, nl); name[nl] = 0; r.p += nl;
            int dl = rd16(&r); if (r.p + dl > len) { free(name); break; }
            if (nents == ecap) { ecap = ecap ? ecap * 2 : 1024; ents = (Ent *)realloc(ents, ecap * sizeof(Ent)); }
            ents[nents].name = name; ents[nents].p = b + r.p; ents[nents].len = dl; nents++;
            r.p += dl;
        }
    }
    if (!nents) return -1;
    hsz = 1; while (hsz < nents * 2) hsz <<= 1;
    htab = (int *)malloc(hsz * sizeof(int)); for (int i = 0; i < hsz; i++) htab[i] = -1;
    for (int i = 0; i < nents; i++) {
        uint32_t h = hstr(ents[i].name) & (hsz - 1);
        while (htab[h] >= 0) h = (h + 1) & (hsz - 1);
        htab[h] = i;
    }
    char path[640]; snprintf(path, sizeof path, "%s/sh/lan/en.lan", dir);
    int ll; uint8_t *lb = read_all(path, &ll);
    if (lb) {
        Rd r = { lb, 0, ll, 0 }; nlan = rd16(&r); lan = (char **)calloc(nlan, sizeof(char *));
        for (int i = 0; i < nlan && !r.err; i++) lan[i] = rdutf(&r);
    }
    return 0;
}
int ink_nentries(void) { return nents; }
const uint8_t *ink_file(const char *name, int *len) {
    if (!hsz) return NULL;
    uint32_t h = hstr(name) & (hsz - 1);
    while (htab[h] >= 0) {
        Ent *e = &ents[htab[h]];
        if (!strcmp(e->name, name)) { if (len) *len = e->len; return e->p; }
        h = (h + 1) & (hsz - 1);
    }
    return NULL;
}
const char *ink_lan(int idx) { return (idx >= 0 && idx < nlan && lan[idx]) ? lan[idx] : "???"; }

/* strings starting with '$' reference the language table by base-36 index */
static char *resolve_str(char *s) {
    if (s[0] == '$' && s[1]) {
        char *end; long v = strtol(s + 1, &end, 36);
        const char *t = (*end == 0) ? ink_lan((int)v) : "???";
        char *n = strdup(t); free(s); return n;
    }
    return s;
}

/* ------------------------------------------------------------------ images */
typedef struct ImgC { char key[96]; Image img; int ok; struct ImgC *next; } ImgC;
static ImgC *imgcache;
static void image_flush(void) {
    while (imgcache) { ImgC *n = imgcache->next; if (imgcache->ok == 1) stbi_image_free(imgcache->img.px); else if (imgcache->ok == 2) free(imgcache->img.px); free(imgcache); imgcache = n; }
}

/* Orientation o (0-7) as stored in room files. The original maps it to the MIDP
 * transforms {NONE, MIRROR, ROT90, MIRROR_ROT90, ROT180, MIRROR_ROT180, ROT270, MIRROR_ROT270}.
 * fwd() gives where source pixel (sx,sy) lands in the transformed image. */
static void xf_fwd(int o, int w, int h, int sx, int sy, int *dx, int *dy) {
    switch (o & 7) {
    default: *dx = sx;         *dy = sy;         break;   /* none */
    case 1:  *dx = w - 1 - sx; *dy = sy;         break;   /* mirror */
    case 2:  *dx = h - 1 - sy; *dy = sx;         break;   /* rot90 */
    case 3:  *dx = h - 1 - sy; *dy = w - 1 - sx; break;   /* mirror + rot90 */
    case 4:  *dx = w - 1 - sx; *dy = h - 1 - sy; break;   /* rot180 */
    case 5:  *dx = sx;         *dy = h - 1 - sy; break;   /* mirror + rot180 (vertical flip) */
    case 6:  *dx = sy;         *dy = w - 1 - sx; break;   /* rot270 */
    case 7:  *dx = sy;         *dy = sx;         break;   /* mirror + rot270 (transpose) */
    }
}
/* anchor offsets after transform: original M.a / M.b position formulas */
static void xf_anchor(int o, int w, int h, int ox, int oy, int *nx, int *ny) {
    switch (o & 7) {
    default: *nx = ox;     *ny = oy;     break;
    case 1:  *nx = w - ox; *ny = oy;     break;
    case 2:  *nx = h - oy; *ny = ox;     break;
    case 3:  *nx = h - oy; *ny = w - ox; break;
    case 4:  *nx = w - ox; *ny = h - oy; break;
    case 5:  *nx = ox;     *ny = h - oy; break;
    case 6:  *nx = oy;     *ny = w - ox; break;
    case 7:  *nx = oy;     *ny = ox;     break;
    }
}
Image *ink_image_o(const char *name, int num, int o) {
    Image *src = ink_image(name, num);
    if (!src || (o & 7) == 0) return src;
    char key[96];
    if (name) snprintf(key, sizeof key, "~%d/%.60s", o & 7, name); else snprintf(key, sizeof key, "~%d/#%d", o & 7, num);
    for (ImgC *c = imgcache; c; c = c->next) if (!strcmp(c->key, key)) return c->ok ? &c->img : NULL;
    ImgC *c = (ImgC *)calloc(1, sizeof(ImgC)); memcpy(c->key, key, sizeof key);
    c->next = imgcache; imgcache = c;
    int w = src->w, h = src->h, rot = (o & 2) != 0;
    int nw = rot ? h : w, nh = rot ? w : h;
    uint32_t *px = (uint32_t *)malloc((size_t)nw * nh * 4);
    if (!px) return NULL;
    for (int sy = 0; sy < h; sy++) for (int sx = 0; sx < w; sx++) {
        int dx, dy; xf_fwd(o, w, h, sx, sy, &dx, &dy);
        px[dy * nw + dx] = src->px[sy * w + sx];
    }
    c->img.w = nw; c->img.h = nh; c->img.px = px; c->ok = 2;   /* 2 = malloc'd, not stbi */
    xf_anchor(o, w, h, src->ox, src->oy, &c->img.ox, &c->img.oy);
    return &c->img;
}

Image *ink_image(const char *name, int num) {
    char key[96];
    if (name) snprintf(key, sizeof key, "sh/gfx/transform0/%.60s.png", name);
    else snprintf(key, sizeof key, "sh/gfx/transform0/%d.png", num);
    for (ImgC *c = imgcache; c; c = c->next) if (!strcmp(c->key, key)) return c->ok ? &c->img : NULL;
    ImgC *c = (ImgC *)calloc(1, sizeof(ImgC)); memcpy(c->key, key, sizeof key);
    c->next = imgcache; imgcache = c;
    int len; const uint8_t *b = ink_file(key, &len);
    if (!b) return NULL;
    int w, h, comp; uint8_t *px = stbi_load_from_memory(b, len, &w, &h, &comp, 4);
    if (!px) return NULL;
    c->img.w = w; c->img.h = h; c->img.px = (uint32_t *)px; c->ok = 1;
    /* anchor point from the PNG oFFs chunk */
    for (int p = 8; p + 20 <= len;) {
        uint32_t cl = ((uint32_t)b[p] << 24) | (b[p+1] << 16) | (b[p+2] << 8) | b[p+3];
        if (!memcmp(b + p + 4, "oFFs", 4) && cl >= 8) {
            c->img.ox = (int32_t)(((uint32_t)b[p+8] << 24) | (b[p+9] << 16) | (b[p+10] << 8) | b[p+11]);
            c->img.oy = (int32_t)(((uint32_t)b[p+12] << 24) | (b[p+13] << 16) | (b[p+14] << 8) | b[p+15]);
            break;
        }
        if (!memcmp(b + p + 4, "IDAT", 4)) break;
        p += 12 + (int)cl;
    }
    return &c->img;
}

/* loose PNG file next to the EBOOT (intro art); anchor 0,0 */
Image *ink_load_png(const char *path) {
    int len; uint8_t *b = read_all(path, &len); if (!b) return NULL;
    int w, h, comp; uint8_t *px = stbi_load_from_memory(b, len, &w, &h, &comp, 4); free(b);
    if (!px) return NULL;
    Image *im = (Image *)calloc(1, sizeof(Image)); im->w = w; im->h = h; im->px = (uint32_t *)px;
    return im;
}

/* --------------------------------------------------------------- variables */
typedef struct { char *k, *v; } Var;
static Var *vars; static int nvars, vcap;
static int var_find(const char *k) { for (int i = 0; i < nvars; i++) if (!strcmp(vars[i].k, k)) return i; return -1; }
const char *var_get(const char *k) { int i = var_find(k); return i < 0 ? NULL : vars[i].v; }
static void var_del(const char *k) {
    int i = var_find(k); if (i < 0) return;
    free(vars[i].k); free(vars[i].v); vars[i] = vars[--nvars];
}
void var_set_str(const char *k, const char *v) {
    int i = var_find(k);
    if (i >= 0) { char *n = strdup(v); free(vars[i].v); vars[i].v = n; return; }
    if (nvars == vcap) { vcap = vcap ? vcap * 2 : 256; vars = (Var *)realloc(vars, vcap * sizeof(Var)); }
    vars[nvars].k = strdup(k); vars[nvars].v = strdup(v); nvars++;
}
void var_set_int(const char *k, int v) {
    if (v == 0) { var_del(k); return; }
    char b[24]; snprintf(b, sizeof b, "%d", v); var_set_str(k, b);
}
static int str_int(const char *s) {           /* null -> 0, number -> value, other text -> 1 */
    if (!s) return 0;
    char *end; long v = strtol(s, &end, 10);
    return (end != s && *end == 0) ? (int)v : 1;
}
int var_int(const char *k) { return str_int(var_get(k)); }

int inv_list(const char **names, int max) {
    int n = 0;
    for (int i = 0; i < nvars && n < max; i++)
        if (!strncmp(vars[i].k, "inv-", 4)) names[n++] = vars[i].k + 4;
    return n;
}

/* ----------------------------------------------------------------- scripts */
typedef struct ScrC { Script *s; struct ScrC *next; } ScrC;
static ScrC *scrcache;

static Script *script_parse(const char *name, const uint8_t *b, int len) {
    Rd r = { b, 0, len, 0 };
    Script *s = (Script *)calloc(1, sizeof(Script)); snprintf(s->name, sizeof s->name, "%s", name);
    s->nstr = rd8(&r); s->str = (char **)calloc(s->nstr + 1, sizeof(char *));
    for (int i = 0; i < s->nstr; i++) s->str[i] = resolve_str(rdutf(&r));
    static const int secs[5] = { 5, 1, 2, 3, 4 };
    for (int k = 0; k < 5; k++) { int cnt = rd8(&r); r.p += cnt * (secs[k] == 3 ? 2 : 1); }
    s->deftype = rd8(&r);
    if (s->deftype == 1) { int i = rd8(&r); if (i >= 1 && i <= s->nstr) s->defstr = s->str[i - 1]; }
    else if (s->deftype == 2) s->defint = rd16(&r);
    for (int i = 0; i < 57; i++) s->propoff[i] = -1;
    int np = rd8(&r);
    for (int i = 0; i < np; i++) { int id = rd8(&r), off = rd16(&r); if (id < 57) s->propoff[id] = off; }
    s->codelen = rd16(&r); s->code = b + r.p;
    if (r.err || r.p + s->codelen > len) { free(s); return NULL; }
    return s;
}
static Script *script_get(const char *name) {
    if (!name) return NULL;
    for (ScrC *c = scrcache; c; c = c->next) if (!strcmp(c->s->name, name)) return c->s;
    char path[96]; snprintf(path, sizeof path, "sh/scr/%.60s.bin", name);
    int len; const uint8_t *b = ink_file(path, &len); if (!b) return NULL;
    Script *s = script_parse(name, b, len); if (!s) return NULL;
    ScrC *c = (ScrC *)malloc(sizeof *c); c->s = s; c->next = scrcache; scrcache = c;
    return s;
}

/* ------------------------------------------------------------------- rooms */
static Room room; static char cur_room[40];
Room *game_room(void) { return &room; }
const char *game_room_name(void) { return cur_room; }

static void room_free(void) {
    for (int i = 0; i < room.nitems; i++) free(room.items[i].img);
    free(room.items); room.items = NULL; room.nitems = 0;
    for (int i = 0; i < room.nstr; i++) free(room.str[i]);
    free(room.str); room.str = NULL; room.nstr = 0;
}

int game_load_room(const char *name) {
    char path[96]; snprintf(path, sizeof path, "sh/rom/%.60s.bin", name);
    int len; const uint8_t *b = ink_file(path, &len);
    if (!b) { host_log("room not found: %s", name); return -1; }
    room_free();
    image_flush();
    Rd r = { b, 0, len, 0 };
    room.nstr = rd8(&r); room.str = (char **)calloc(room.nstr + 1, sizeof(char *));
    for (int i = 0; i < room.nstr; i++) room.str[i] = resolve_str(rdutf(&r));
    static const int secsz[3] = { 1, 2, 3 };
    for (int k = 0; k < 3; k++) { int cnt = rd8(&r); r.p += cnt * secsz[k]; }
    room.nitems = rd8(&r); room.items = (Item *)calloc(room.nitems + 1, sizeof(Item));
    for (int i = 0; i < room.nitems; i++) {
        Item *it = &room.items[i]; it->type = rd8(&r); it->imgnum = -1;
        if (it->type == 1) {
            it->x = rds16(&r); it->y = rds16(&r); it->o = rd8(&r);
            int k = rd8(&r);
            if (k == 1) { int si = rd8(&r); if (si >= 1 && si <= room.nstr) it->img = strdup(room.str[si - 1]); }
            else if (k == 2) it->imgnum = rd16(&r);
        } else if (it->type >= 2 && it->type <= 6) {
            it->x = rds16(&r); it->y = rds16(&r); it->w = rd8(&r); it->h = rd8(&r);
        }
        int k = rd8(&r);
        if (k && k <= room.nstr) it->scr = script_get(room.str[k - 1]);
        it->visible = 1; it->active = 1;
    }
    snprintf(room.name, sizeof room.name, "%s", name);
    snprintf(cur_room, sizeof cur_room, "%s", name);
#ifdef PC_BUILD
    fprintf(stderr, "[room] %s (%d items)\n", name, room.nitems);
#endif
    return r.err ? -2 : 0;
}

/* ---------------------------------------------------------------------- VM */
static const Val V_none = { V_NULL, 0, NULL, NULL, 0 };
static Val vint(int i) { Val v = { V_INT, i, NULL, NULL, 0 }; return v; }
static Val vstr(const char *s) { Val v = { V_STR, 0, s, NULL, 0 }; return v; }

static char tmpbuf[16][48]; static int tmpi;
static const char *val_str(Val v) {
    if (v.k == V_STR) return v.s ? v.s : "";
    if (v.k == V_INT) { char *b = tmpbuf[tmpi++ & 15]; snprintf(b, 48, "%d", v.i); return b; }
    return "";
}
static int val_int(Val v) {
    if (v.k == V_NULL) return 0;
    if (v.k == V_INT) return v.i;
    if (v.k == V_STR) return str_int(v.s);
    return 1;
}
static int val_true(Val v) {
    if (v.k == V_NULL) return 0;
    if (v.k == V_INT) return v.i != 0;
    if (v.k == V_STR) return v.s && v.s[0] && strcmp(v.s, "0") != 0;
    return 1;
}

static Ctx *pending;
static void adopt(Ctx *c) { pending = (Ctx *)malloc(sizeof *pending); *pending = *c; }
/* state set by scripts, read by the UI */
int  g_gun_drawn;                    /* op30 / op39 */
int  g_game_over;                    /* op38 */
char g_cursor[40], g_cursor_hover[40];   /* op51 / op52 cursor override */
uint32_t g_flash_color, g_flash_until;   /* op45 screen flash */
char g_used_item[64];                /* inventory item being used on an object (op18) */
char g_actionkey[12][40];            /* op53: phone key -> script (star, pound, 0-9) */
char g_choice_text[8][96]; int g_choice_val[8], g_choice_n, g_choice_asking, g_choice_answer;
char g_choice_title[96];
static int actionkey_index(const char *k) {
    if (!strcmp(k, "actionkey_star")) return 0;
    if (!strcmp(k, "actionkey_pound")) return 1;
    if (!strncmp(k, "actionkey_num", 13) && k[13] >= '0' && k[13] <= '9' && !k[14]) return 2 + (k[13] - '0');
    return -1;
}
static uint32_t now_ms, wait_until;
static char room_req[40]; static int room_req_set;
static char *say_text;
static Val arrpool[2048]; static int arrtop;

static int c8(Ctx *c) { if (c->pc < c->s->codelen) return c->s->code[c->pc++]; c->state = 2; return 0; }
static int cN(Ctx *c, int n) {
    uint32_t v = 0; for (int i = 0; i < n; i++) v = (v << 8) | (uint32_t)c8(c);
    if (n == 1) return (int8_t)v;
    if (n == 2) return (int16_t)v;
    return (int32_t)v;
}
static const char *sstr(Script *s, int i) { return (i >= 1 && i <= s->nstr) ? s->str[i - 1] : ""; }

void game_goto(const char *name, int push) {
    if (!strcmp(name, "back")) {
        int n = var_int("room-size");
        if (n <= 0) return;
        char k[24]; snprintf(k, sizeof k, "room-%d", n);
        const char *top = var_get(k); if (!top) return;
        snprintf(room_req, sizeof room_req, "%s", top); room_req_set = 1;
        var_set_int(k, 0); var_set_int("room-size", n - 1);
        return;
    }
    if (push && cur_room[0] && strcmp(name, cur_room)) {
        int n = var_int("room-size") + 1; char k[24]; snprintf(k, sizeof k, "room-%d", n);
        var_set_str(k, cur_room); var_set_int("room-size", n);
    }
    snprintf(room_req, sizeof room_req, "%s", name); room_req_set = 1;
}
const char *game_take_room_request(void) {
    if (!room_req_set) return NULL;
    room_req_set = 0;
    return room_req;
}

static void set_say(const char *t) { char *n = strdup(t); free(say_text); say_text = n; }

static Val node(Ctx *c);

/* engine commands (the original's g.a(c, op, args)) */
static Val command(Ctx *c, int op, Val *a, int n) {
    switch (op) {
    case 10: {                                    /* set variable; s_* are engine settings */
        if (n < 2) break;
        const char *k = val_str(a[0]);
        if (!strncmp(k, "s_", 2)) break;
        if (a[1].k == V_INT) var_set_int(k, a[1].i);
        else if (a[1].k == V_STR) var_set_str(k, a[1].s);
        else var_set_int(k, 0);
        break;
    }
    case 22:                                      /* change room */
        if (n > 0) game_goto(val_str(a[0]), n > 2 && val_true(a[2]));
        c->state = 2; break;
    case 21: {                                    /* give item */
        char k[96]; snprintf(k, sizeof k, "inv-%.80s", val_str(a[0]));
        var_set_int(k, var_int(k) + (n > 1 ? val_int(a[1]) : 1)); break;
    }
    case 30: g_gun_drawn = 1; break;                                 /* draw gun */
    case 31: return vint(g_gun_drawn);                               /* gun drawn? */
    case 39: g_gun_drawn = 0; break;                                 /* holster / end fight */
    case 51:                                                         /* set cursor (normal, hover) */
        snprintf(g_cursor, sizeof g_cursor, "%s", n > 0 ? val_str(a[0]) : "");
        snprintf(g_cursor_hover, sizeof g_cursor_hover, "%s", n > 1 ? val_str(a[1]) : g_cursor);
        break;
    case 52: g_cursor[0] = g_cursor_hover[0] = 0; break;             /* default cursor */
    case 53: { int k = n > 1 ? actionkey_index(val_str(a[0])) : -1;  /* bind phone key */
               if (k >= 0) snprintf(g_actionkey[k], sizeof g_actionkey[k], "%s", val_str(a[1])); break; }
    case 54: { int k = n > 0 ? actionkey_index(val_str(a[0])) : -1;  /* unbind */
               if (k >= 0) g_actionkey[k][0] = 0; break; }
    case 45:                                                         /* screen flash: img, colour, ms */
        g_flash_color = n > 1 ? (uint32_t)val_int(a[1]) : 0xFF0000;
        g_flash_until = now_ms + (n > 2 ? (uint32_t)val_int(a[2]) : 500);
        break;
    case 24:                                      /* add an option to the next question */
        if (n > 0 && g_choice_n < 8) {
            snprintf(g_choice_text[g_choice_n], sizeof g_choice_text[0], "%s", val_str(a[0]));
            g_choice_val[g_choice_n] = n > 1 ? val_int(a[1]) : g_choice_n + 1;
            if (n > 2) snprintf(g_choice_title, sizeof g_choice_title, "%s", val_str(a[2]));
            g_choice_n++;
        }
        break;
    case 55:                                      /* story screen: show its text */
        if (n > 0) { set_say(val_str(a[0])); c->state = 4; }
        break;
    default: break;                               /* sound, cursor, battle UI: not ported */
    }
    return V_none;
}

static Val node(Ctx *c) {
    int hdr = c8(c); int op = hdr & 63; int argc = hdr >> 6;
    if (argc == 3) argc = c8(c);
    if (c->state != 1) return V_none;
    if (op == 5) return vint(cN(c, argc == 0 ? 1 : argc == 1 ? 2 : 4));
    if (op == 6) return vstr(sstr(c->s, c8(c)));
    if (op == 2) { c->state = 2; return V_none; }
    Val a[32]; int na = argc > 32 ? 32 : argc;
    for (int i = 0; i < 32; i++) a[i] = V_none;
    for (int i = 0; i < argc; i++) { Val v = node(c); if (i < 32) a[i] = v; }
    if (c->state != 1) return V_none;
    Val r = V_none;
    switch (op) {
    case 1: c->state = 3; r = na ? a[0] : V_none; break;            /* return */
    case 9: { const char *v = var_get(val_str(a[0])); r = vstr(v ? v : "0"); break; }
    case 11: case 12: {
        const char *k = val_str(a[0]);
        int v = var_int(k), d = argc < 2 ? 1 : val_int(a[1]);
        if (op == 11) { v += d; if (argc == 3) { int m = val_int(a[2]); if (m < v) v = m; } }
        else          { v -= d; if (argc == 3) { int m = val_int(a[2]); if (m > v) v = m; } }
        char kk[96]; snprintf(kk, sizeof kk, "%s", k); var_set_int(kk, v); break;
    }
    case 3: c->pc += val_int(a[0]); break;                           /* jump */
    case 4: if (val_int(a[0]) == 0) c->pc += val_int(a[1]); break;   /* jump if false */
    case 14: { int s = 0; for (int i = 0; i < na; i++) s += val_int(a[i]); r = vint(s); break; }
    case 44: { int s = val_int(a[0]); for (int i = 1; i < na; i++) s -= val_int(a[i]); r = vint(s); break; }
    case 8:  r = vint(val_int(a[0]) == 0); break;
    case 16: { int s = 1; for (int i = 0; i < na; i++) if (!val_int(a[i])) s = 0; r = vint(s); break; }
    case 17: { int s = 0; for (int i = 0; i < na; i++) if (val_int(a[i])) s = 1; r = vint(s); break; }
    case 15: {                                                       /* equals */
        int s = 1;
        if (a[0].k == V_STR) { for (int i = 1; i < na && s; i++) if (strcmp(a[0].s, val_str(a[i]))) s = 0; }
        else for (int i = 1; i < na && s; i++) {
            if (a[i].k == V_INT) { if (val_int(a[0]) != a[i].i) s = 0; }
            else if (strcmp(val_str(a[0]), val_str(a[i]))) s = 0;
        }
        r = vint(s); break;
    }
    case 40: r = vint(val_int(a[0]) > val_int(a[1])); break;
    case 41: r = vint(val_int(a[0]) < val_int(a[1])); break;
    case 7: {                                                        /* array */
        if (arrtop + na > 2048) arrtop = 0;
        r.k = V_ARR; r.a = &arrpool[arrtop]; r.n = na;
        for (int i = 0; i < na; i++) arrpool[arrtop++] = a[i];
        break;
    }
    case 13: case 37:                                                /* say: pauses */
        set_say(val_str(a[0])); c->state = 4; break;
    case 42: {                                                       /* remove item */
        char k[96]; snprintf(k, sizeof k, "inv-%.80s", val_str(a[0]));
        int v = var_int(k) - (argc > 1 ? val_int(a[1]) : 1); var_set_int(k, v > 0 ? v : 0); break;
    }
    case 19: { char k[96]; snprintf(k, sizeof k, "inv-%.80s", val_str(a[0])); r = vint(var_int(k) != 0); break; }
    case 20: { char k[96]; snprintf(k, sizeof k, "inv-%.80s", val_str(a[0])); r = vint(var_int(k) == 0); break; }
    case 43: { char k[96]; snprintf(k, sizeof k, "inv-%.80s", val_str(a[0])); r = vint(var_int(k)); break; }
    case 28: { int m = argc == 0 ? 2 : val_int(a[0]); r = vint(m > 0 ? (rand() % m) : 0); break; }
    case 29: wait_until = now_ms + (uint32_t)val_int(a[0]); c->state = 5; break;   /* wait ms */
    case 23: {                                                       /* play sound cue */
        char path[96]; snprintf(path, sizeof path, "sh/sfx/mid/%.60s.mid", val_str(a[0]));
        int len; const uint8_t *m = ink_file(path, &len);
        int loops = argc > 1 ? val_int(a[1]) : 1;
        if (m) sound_play(m, len, loops == 0 ? 1 : loops);
        break;
    }
    case 49: sound_stop(); break;                                    /* stop sound */
    case 18: r = vstr(g_used_item); break;                          /* item being used */
    case 38: g_game_over = 1; break;                                 /* game over */
    case 25:                                                         /* ask the question built with op24 */
        if (g_choice_n > 0) { g_choice_asking = 1; c->state = 4; }
        break;
    case 26: r = vint(g_choice_answer); break;                       /* the answer */
    case 27: r = vint(g_choice_answer == val_int(a[0])); break;      /* answer == x ? */
    case 48: break;
    default: r = command(c, op, a, na); break;
    }
    return r;
}

static Val run(Ctx *c, Val dflt) {
    Val res = dflt;
    while (c->state == 1) res = node(c);
    return res;
}

int item_has(Item *it, int pid) { return it->scr && pid >= 0 && pid < 57 && it->scr->propoff[pid] >= 0; }

/* evaluate a property for its value; side effects that would pause are dropped */
Val item_prop(Item *it, int pid, Val dflt) {
    if (!item_has(it, pid)) return dflt;
    Ctx c = { it->scr, it->scr->propoff[pid], 1, it };
    char *saved = say_text ? strdup(say_text) : NULL;
    int saved_req = room_req_set;
    Val v = run(&c, dflt);
    if (c.state == 4 || c.state == 5) {
        if (!pending) { adopt(&c); free(saved); return dflt; }    /* like the original: the paused script continues later */
        free(say_text); say_text = saved; room_req_set = saved_req; return dflt;
    }
    free(saved);
    if (c.state != 3) return dflt;      /* fell off the end without returning */
    return v;
}


int game_paused(void) { return pending != NULL; }
int game_pause_kind(void) { return pending ? pending->state : 0; }

int game_run_prop(Item *it, int pid) {
    if (pending) return 1;
    if (!item_has(it, pid)) return 0;
    Ctx c = { it->scr, it->scr->propoff[pid], 1, it };
    run(&c, V_none);
    if (c.state == 4 || c.state == 5) { adopt(&c); return 1; }
    return 0;
}
void game_answer(int value) {                    /* UI picked an option (or cancelled with 0) */
    g_choice_answer = value; g_choice_asking = 0; g_choice_n = 0; g_choice_title[0] = 0;
}
int game_resume(void) {
    if (!pending) return 0;
    Ctx c = *pending; free(pending); pending = NULL;
    c.state = 1; wait_until = 0;
    run(&c, V_none);
    if (c.state == 4 || c.state == 5) { adopt(&c); return 1; }
    return 0;
}
void game_tick(uint32_t ms) {
    now_ms = ms;
    if (pending && pending->state == 5 && now_ms >= wait_until) game_resume();
}

static int init_idx;
void game_begin_room_init(void) { init_idx = 0; }
int game_run_room_init(void) {
    while (init_idx < room.nitems) {
        if (pending || room_req_set) return 1;
        Item *it = &room.items[init_idx++];
        if (item_has(it, P_INIT) && game_run_prop(it, P_INIT)) return 1;
    }
    return pending != NULL || room_req_set;
}
void game_back(void) { game_goto("back", 0); }
const char *game_say_text(void) { return say_text; }

/* ---------------------------------------------------------- save / load */
int game_save(const char *path) {
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    fprintf(f, "SHO1\n%s\n%d\n", cur_room, g_gun_drawn);
    for (int i = 0; i < nvars; i++) fprintf(f, "%s\t%s\n", vars[i].k, vars[i].v);
    fclose(f); return 0;
}
int game_save_exists(const char *path) { FILE *f = fopen(path, "rb"); if (!f) return 0; fclose(f); return 1; }
int game_restore(const char *path) {
    int len; uint8_t *b = read_all(path, &len); if (!b) return -1;
    char *p = (char *)b, *line; int ln = 0; char room_name[40] = "";
    while (nvars) var_del(vars[0].k);
    while ((line = strsep(&p, "\n")) != NULL) {
        if (ln == 0 && strcmp(line, "SHO1")) { free(b); return -2; }
        if (ln == 1) snprintf(room_name, sizeof room_name, "%s", line);
        else if (ln == 2) g_gun_drawn = atoi(line);
        else if (ln > 2 && *line) { char *t = strchr(line, '\t'); if (t) { *t = 0; var_set_str(line, t + 1); } }
        ln++;
    }
    free(b);
    if (!room_name[0]) return -3;
    snprintf(room_req, sizeof room_req, "%s", room_name); room_req_set = 1;
    return 0;
}
void game_reset(void) {
    while (nvars) var_del(vars[0].k);
    g_gun_drawn = 0; g_game_over = 0; g_cursor[0] = g_cursor_hover[0] = 0; g_flash_until = 0; g_used_item[0] = 0;
    memset(g_actionkey, 0, sizeof g_actionkey);
    g_choice_n = g_choice_asking = g_choice_answer = 0; g_choice_title[0] = 0;
    if (pending) { free(pending); pending = NULL; }
    room_req_set = 0;
}
uint32_t game_now(void) { return now_ms; }
/* run a property of a script that is not placed in the room (key shortcuts) */
int game_run_script(const char *name, int pid) {
    static Item tmp; Script *sc = script_get(name); if (!sc) return 0;
    memset(&tmp, 0, sizeof tmp); tmp.scr = sc; tmp.visible = tmp.active = 1;
    return game_run_prop(&tmp, pid);
}
const char *script_display_name(const char *name) {
    Script *sc = script_get(name); if (!sc) return name;
    Item tmp; memset(&tmp, 0, sizeof tmp); tmp.scr = sc;
    Val v = item_prop(&tmp, P_NAME, V_none);
    return (v.k == V_STR && v.s && v.s[0]) ? v.s : name;
}

/* ------------------------------------------------------------- hit testing */
static Image *item_image(Item *it) {
    Val img = it->scr ? item_prop(it, P_IMAGE, V_none) : V_none;
    if (img.k == V_STR && img.s && img.s[0]) { Image *im = ink_image_o(img.s, 0, it->o); if (im) return im; }
    if (img.k == V_INT) { Image *im = ink_image_o(NULL, img.i, it->o); if (im) return im; }
    if (it->img) return ink_image_o(it->img, 0, it->o);
    if (it->imgnum >= 0) return ink_image_o(NULL, it->imgnum, it->o);
    if (it->scr && it->scr->defstr) return ink_image_o(it->scr->defstr, 0, it->o);
    return NULL;
}
Image *item_current_image(Item *it) { return item_image(it); }

void room_refresh(void) {
    for (int i = 0; i < room.nitems; i++) {
        Item *it = &room.items[i];
        it->visible = it->scr ? val_true(item_prop(it, P_VISIBLE, vint(1))) : 1;
        it->active  = it->scr ? val_true(item_prop(it, P_ACTIVE,  vint(1))) : 1;
        if (it->type == 1) {
            Image *im = item_image(it);
            if (im) { it->bx0 = it->x - im->ox; it->by0 = it->y - im->oy; it->bx1 = it->bx0 + im->w; it->by1 = it->by0 + im->h; }
            else it->bx0 = it->by0 = it->bx1 = it->by1 = 0;
        } else { it->bx0 = it->x; it->by0 = it->y; it->bx1 = it->x + it->w; it->by1 = it->y + it->h; }
    }
}
int item_hit(Item *it, int wx, int wy) {
    if (!it->visible || !it->active) return 0;
    return wx >= it->bx0 && wx < it->bx1 && wy >= it->by0 && wy < it->by1;
}
