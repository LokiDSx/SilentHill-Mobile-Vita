/* PC test harness: scripted input, dumps frames as PPM.
 * tokens: x o (press), hu:N hd:N hl:N hr:N (hold N frames), w:N (wait), at:X:Y (move cursor), shot:file */
#include "game.h"
#include "sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t fb[SCR_W * SCR_H]; static uint32_t ms;
static FILE *wav; static long wav_bytes;
static void step(uint32_t pressed, uint32_t held) {
    Pad p = { pressed, held, 0, 0 }; ms += 16; ui_frame(fb, SCR_W, &p, ms);
    if (wav) { int16_t buf[706 * 2]; sound_render(buf, 706); fwrite(buf, 2, 706 * 2, wav); wav_bytes += 706 * 4; }
}
static void wav_close(void) {
    if (!wav) return;
    uint32_t h[11] = { 0x46464952, 36 + wav_bytes, 0x45564157, 0x20746d66, 16, 0x00020001, 44100, 44100 * 4, 0x00100004, 0x61746164, wav_bytes };
    fseek(wav, 0, SEEK_SET); fwrite(h, 4, 11, wav); fclose(wav); wav = NULL;
}
static void shot(const char *f) {
    FILE *o = fopen(f, "wb"); fprintf(o, "P6\n%d %d\n255\n", SCR_W, SCR_H);
    for (int i = 0; i < SCR_W * SCR_H; i++) { uint32_t c = fb[i]; fputc(c & 255, o); fputc((c >> 8) & 255, o); fputc((c >> 16) & 255, o); }
    fclose(o);
}
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s datadir script\n", argv[0]); return 1; }
    int e = ui_init(argv[1]); if (e) { fprintf(stderr, "init failed %d\n", e); return 1; }
    sound_init();
    if (getenv("WAV")) { wav = fopen(getenv("WAV"), "wb"); fseek(wav, 44, SEEK_SET); }
    step(0, 0);
    char *sc = strdup(argv[2]);
    for (char *t = strtok(sc, ","); t; t = strtok(NULL, ",")) {
        if (!strcmp(t, "x")) { step(B_CROSS, 0); step(0, 0); }
        else if (!strcmp(t, "o")) { step(B_CIRCLE, 0); step(0, 0); }
        else if (!strcmp(t, "pu")) { step(B_UP, B_UP); step(0, 0); }
        else if (!strcmp(t, "pd")) { step(B_DOWN, B_DOWN); step(0, 0); }
        else if (!strcmp(t, "pl")) { step(B_LEFT, B_LEFT); step(0, 0); }
        else if (!strcmp(t, "pr")) { step(B_RIGHT, B_RIGHT); step(0, 0); }
        else if (!strcmp(t, "tri")) { step(B_TRI, B_TRI); step(0, 0); }
        else if (!strcmp(t, "st")) { step(B_START, B_START); step(0, 0); }
        else if (!strcmp(t, "sel")) { step(B_SELECT, B_SELECT); step(0, 0); }
        else if (!strcmp(t, "L")) { step(B_L, B_L); step(0, 0); }
        else if (!strcmp(t, "R")) { step(B_R, B_R); step(0, 0); }
        else if (!strncmp(t, "w:", 2)) { for (int i = atoi(t + 2); i > 0; i--) step(0, 0); }
        else if (t[0] == 'h' && t[2] == ':') {
            uint32_t b = t[1] == 'u' ? B_UP : t[1] == 'd' ? B_DOWN : t[1] == 'l' ? B_LEFT : B_RIGHT;
            for (int i = atoi(t + 3); i > 0; i--) step(0, b);
        } else if (!strncmp(t, "shot:", 5)) shot(t + 5);
        else if (!strncmp(t, "snd:", 4)) { extern const uint8_t *ink_file(const char*, int*); char pth[96]; snprintf(pth, sizeof pth, "sh/sfx/mid/%s.mid", t + 4); int l; const uint8_t *d = ink_file(pth, &l); sound_play(d, l, 1); }
        else if (!strncmp(t, "var:", 4)) { extern void var_set_str(const char*, const char*); extern const char *ink_lan(int); char k[64]; char *e = strchr(t + 4, '='); if (e) { snprintf(k, sizeof k, "%.*s", (int)(e - t - 4), t + 4); const char *v = e + 1; if (v[0] == '$') v = ink_lan((int)strtol(v + 1, NULL, 36)); var_set_str(k, v); } }
        else if (!strncmp(t, "dump:", 5)) { extern const char *var_get(const char*); const char *v = var_get(t + 5); fprintf(stderr, "[var] %s=%s\n", t + 5, v ? v : "(unset)"); }
        else if (!strncmp(t, "room:", 5)) { extern void ui_debug_goto(const char *); ui_debug_goto(t + 5); step(0, 0); }
    }
    wav_close();
    return 0;
}
