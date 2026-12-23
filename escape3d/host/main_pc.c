/* PC test harness (32-bit build): runs the game and its menus headless and writes screenshots.
 * usage: sh_pc <datadir> "<script>"
 *   f:<n>            run n ticks (50 ms) with no buttons
 *   <btn>[:<n>]      hold a PSP button for n ticks (default 1) then release: x o sq tri st sel l r u d le ri
 *   stick:<lx>,<ly>  set the analog stick (-128..127) until changed
 *   shot:<file.ppm>  screenshot (portrait 272x453 logical screen)
 *   direct           drive the game directly (no menus): start:<stage> tap:x,y ... as before */
#include "host.h"
#include "platform.h"
#include "app.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

extern int soft_w, soft_h; extern uint32_t *soft_fb;
static uint64_t fake_ms;
uint64_t plat_millis(void) { return 1300000000000ULL + fake_ms; }
uint32_t host_time_ms(void) { return (uint32_t)fake_ms; }
void host_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
void host_fatal(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); exit(3); }

static void shot(const char *fn) {
    FILE *f = fopen(fn, "wb"); fprintf(f, "P6 %d %d 255\n", soft_w, soft_h);
    for (int i = 0; i < soft_w * soft_h; i++) { uint32_t p = soft_fb[i]; fputc(p & 255, f); fputc(p >> 8 & 255, f); fputc(p >> 16 & 255, f); }
    fclose(f);
}
static int lx, ly; static uint32_t prev;
static FILE *wav;
static void tick(uint32_t held) {
    UiPad p; p.held = held; p.pressed = held & ~prev; p.lx = lx; p.ly = ly; p.motion = 0; p.mx = p.my = p.mz = 0.0f; prev = held;
    extern int be_clear_count; int c0 = be_clear_count;
    fake_ms += 50; ui_frame(&p);
    if (getenv("LOGCLR")) fprintf(stderr, "tick clears %d state %d\n", be_clear_count - c0, ui_state);
    if (wav) { static int16_t b[2205 * 2]; snd_render(b, 2205); fwrite(b, 4, 2205, wav); }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    ui_init();
    if (getenv("WAV")) { wav = fopen(getenv("WAV"), "wb"); }
    if (app_init(argv[1], 272, 453) != 0) { fprintf(stderr, "init failed\n"); return 1; }
    char *s = argc > 2 ? strdup(argv[2]) : strdup("f:10");
    static const struct { const char *n; uint32_t b; } names[] = { { "x", P_CROSS }, { "o", P_CIRCLE }, { "sq", P_SQUARE }, { "tri", P_TRI },
        { "st", P_START }, { "sel", P_SELECT }, { "l", P_L }, { "r", P_R }, { "u", P_UP }, { "d", P_DOWN }, { "le", P_LEFT }, { "ri", P_RIGHT } };
    for (char *t = strtok(s, " "); t; t = strtok(NULL, " ")) {
        int n; float x, y;
        if (sscanf(t, "f:%d", &n) == 1) { for (int i = 0; i < n; i++) tick(0); continue; }
        if (sscanf(t, "stick:%d,%d", &lx, &ly) == 2) continue;
        if (!strncmp(t, "shot:", 5)) { shot(t + 5); continue; }
        if (sscanf(t, "start:%d", &n) == 1) { app_start_stage(n, 0, n == 10, 0); ui_state = 4; continue; }
        if (sscanf(t, "tap:%f,%f", &x, &y) == 2) { app_touch(0, x, y); app_touch(1, x, y); continue; }
        if (!strncmp(t, "find:", 5)) {   /* find:<value> words in GF_Main */
            uint32_t nm = guest_call(img_base + 0x34885, 0), gf = LD32(nm); int v = atoi(t + 5);
            for (uint32_t o = 0; o < 0x1400; o += 4) if ((int)LD32(gf + o) == v) fprintf(stderr, "gf+%x = %d\n", o, v);
            for (uint32_t o = 0; o < 0x1400; o += 1) if (LD8(gf + o) == (uint32_t)v) fprintf(stderr, "gf+%x byte = %d\n", o, v);
            continue;
        }
        if (!strcmp(t, "snap") || !strcmp(t, "diff")) {
            static uint8_t snapb[0x1400]; uint32_t gf = LD32(guest_call(img_base + 0x34885, 0));
            if (t[0] == 's') memcpy(snapb, PTR(gf), sizeof snapb);
            else for (int o = 0; o < 0x1400; o++) if (snapb[o] != LD8(gf + o)) fprintf(stderr, "diff gf+%x %u -> %u\n", o, snapb[o], LD8(gf + o));
            continue;
        }
        unsigned po, pv;
        if (sscanf(t, "poke:%x,%u", &po, &pv) == 2) { uint32_t gf = LD32(guest_call(img_base + 0x34885, 0)); ST32(gf + po, pv); continue; }
        if (sscanf(t, "pokeb:%x,%u", &po, &pv) == 2) { uint32_t gf = LD32(guest_call(img_base + 0x34885, 0)); ST8(gf + po, pv); continue; }
        char nm[16] = { 0 }; n = 1;
        if (sscanf(t, "%15[a-z]:%d", nm, &n) < 1) continue;
        for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) if (!strcmp(names[k].n, nm)) {
            for (int i = 0; i < n; i++) tick(names[k].b);
            tick(0);
        }
    }
    if (wav) fclose(wav);
    return 0;
}
uint32_t mem_free(void) { return 0; }
