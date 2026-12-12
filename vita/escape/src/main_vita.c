/* PS Vita entry point: vita2d presentation of the Java VM's 480x272 ABGR8888 framebuffer,
 * SceCtrl input, SceAudioOut music. Game data lives in ux0:data/SilentHillEscape
 * (your own game.jar and the bundled esc_font.bin). */
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/ctrl.h>
#include <psp2/audioout.h>
#include <psp2/power.h>
#include <psp2/gxm.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <vita2d.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "esc_host.h"
#include "sound.h"

#define SCR_W 480
#define SCR_H 272
#define DATA_DIR   "ux0:data/SilentHillEscape"
#define LOG_PATH   DATA_DIR "/log.txt"

static volatile int running = 1;

/* ------------------------------------------------------------------ log */
static void plog(const char *fmt, ...) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

/* ------------------------------------------------------------- data dir */
static int has_file(const char *dir, const char *name) {
    char p[320];
    snprintf(p, sizeof p, "%s%s", dir, name);
    SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
    if (fd < 0) return 0;
    sceIoClose(fd);
    return 1;
}
static int has_data(const char *dir) {
    return has_file(dir, "/game.jar") && has_file(dir, "/esc_font.bin");
}

/* ------------------------------------------------------- tiny 5x7 font */
/* used only for the "game data missing" screen, before the game's font is loaded */
typedef struct { char c; uint8_t r[7]; } Glyph;
static const Glyph glyphs[] = {
    {'A',{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}}, {'B',{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
    {'C',{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}}, {'D',{0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}},
    {'E',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}}, {'F',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
    {'G',{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}}, {'H',{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
    {'I',{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}}, {'J',{0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
    {'K',{0x11,0x12,0x14,0x18,0x14,0x12,0x11}}, {'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
    {'M',{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}}, {'N',{0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
    {'O',{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}}, {'P',{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
    {'Q',{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}}, {'R',{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
    {'S',{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}}, {'T',{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
    {'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}}, {'V',{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
    {'W',{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}}, {'X',{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
    {'Y',{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}}, {'Z',{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
    {'0',{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}}, {'1',{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
    {'2',{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}}, {'3',{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}},
    {'4',{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}}, {'5',{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
    {'6',{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}}, {'7',{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
    {'8',{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}}, {'9',{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
    {':',{0x00,0x04,0x00,0x00,0x04,0x00,0x00}}, {'/',{0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
    {'_',{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}}, {'.',{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},
    {'-',{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}}, {'!',{0x04,0x04,0x04,0x04,0x04,0x00,0x04}},
    {' ',{0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
};
static const uint8_t *glyph_rows(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (unsigned i = 0; i < sizeof glyphs / sizeof glyphs[0]; i++)
        if (glyphs[i].c == c) return glyphs[i].r;
    return glyphs[sizeof glyphs / sizeof glyphs[0] - 1].r;   /* space */
}
static void text_into(uint32_t *fb, int stride, int x, int y, const char *s, int scale, uint32_t col) {
    for (; *s; s++) {
        const uint8_t *g = glyph_rows(*s);
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (g[r] & (0x10u >> c))
                    for (int dy = 0; dy < scale; dy++)
                        for (int dx = 0; dx < scale; dx++) {
                            int px = x + c * scale + dx, py = y + r * scale + dy;
                            if ((unsigned)px < (unsigned)SCR_W && (unsigned)py < (unsigned)SCR_H)
                                fb[py * stride + px] = col;
                        }
        x += 6 * scale;
    }
}

/* ------------------------------------------------------------ display */
#define TEX_STRIDE (SCR_W * 4)
static uint32_t fb[SCR_W * SCR_H] __attribute__((aligned(64)));

static void present(vita2d_texture *tex) {
    uint8_t *dst = (uint8_t *)vita2d_texture_get_datap(tex);
    unsigned stride = vita2d_texture_get_stride(tex);
    if (stride == TEX_STRIDE) memcpy(dst, fb, sizeof fb);
    else for (int y = 0; y < SCR_H; y++) memcpy(dst + (size_t)y * stride, fb + y * SCR_W, TEX_STRIDE);

    vita2d_start_drawing();
    vita2d_clear_screen();
    /* 480x272 is exactly half of the Vita screen: 2x nearest, no borders */
    vita2d_draw_texture_scale(tex, 0.0f, 0.0f, 2.0f, 2.0f);
    vita2d_end_drawing();
    vita2d_swap_buffers();
}

/* ------------------------------------------------------------- audio */
#define ABLOCK 1024
static int16_t abuf[2][ABLOCK * 2] __attribute__((aligned(64)));
static int audio_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, ABLOCK, 44100, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) { plog("audio port failed %d", port); return 0; }
    int k = 0;
    while (running) {
        sound_render(abuf[k], ABLOCK);
        sceAudioOutOutput(port, abuf[k]);
        k ^= 1;
    }
    sound_stop();
    sceAudioOutReleasePort(port);
    return 0;
}

/* ------------------------------------------------------------- input */
static uint32_t map_buttons(unsigned int b) {
    uint32_t r = 0;
    if (b & SCE_CTRL_UP) r |= ESC_B_UP;             if (b & SCE_CTRL_DOWN) r |= ESC_B_DOWN;
    if (b & SCE_CTRL_LEFT) r |= ESC_B_LEFT;         if (b & SCE_CTRL_RIGHT) r |= ESC_B_RIGHT;
    if (b & SCE_CTRL_CROSS) r |= ESC_B_CROSS;       if (b & SCE_CTRL_CIRCLE) r |= ESC_B_CIRCLE;
    if (b & SCE_CTRL_TRIANGLE) r |= ESC_B_TRI;      if (b & SCE_CTRL_SQUARE) r |= ESC_B_SQUARE;
    if (b & SCE_CTRL_START) r |= ESC_B_START;       if (b & SCE_CTRL_SELECT) r |= ESC_B_SELECT;
    if (b & SCE_CTRL_LTRIGGER) r |= ESC_B_L;        if (b & SCE_CTRL_RTRIGGER) r |= ESC_B_R;
    return r;
}

/* -------------------------------------------------------------- main */
int main(int argc, char **argv) {
    (void)argc; (void)argv;
    scePowerSetArmClockFrequency(444);
    scePowerSetGpuClockFrequency(222);
    scePowerSetBusClockFrequency(222);

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(DATA_DIR, 0777);
    sceIoRemove(LOG_PATH);
    plog("start");

    if (!vita2d_init()) {
        sceKernelExitProcess(0);
        return 0;
    }
    vita2d_set_clear_color(0xFF000000);
    vita2d_texture *tex = vita2d_create_empty_texture_format(SCR_W, SCR_H, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    if (!tex) {
        plog("texture alloc failed");
        vita2d_fini();
        sceKernelExitProcess(0);
        return 0;
    }
    vita2d_texture_set_filters(tex, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);

    /* loading screen: dark blue, like the PSP build */
    memset(fb, 0, sizeof fb);
    for (int i = 0; i < SCR_W * SCR_H; i++) fb[i] = 0xFF401808u;
    present(tex);

    const char *dir = has_data(DATA_DIR) ? DATA_DIR : (has_data("app0:data") ? "app0:data" : NULL);
    int err = dir ? esc_init(dir) : -3;
    plog("esc_init(%s) returned %d", dir ? dir : "none", err);
    if (err != 0) {
        /* data missing: red screen with instructions, and a log on the memory card */
        for (int i = 0; i < SCR_W * SCR_H; i++) fb[i] = 0xFF200040u;
        text_into(fb, SCR_W, 24, 48, "SILENT HILL: THE ESCAPE", 2, 0xFFFFFFFFu);
        text_into(fb, SCR_W, 24, 96, "GAME DATA MISSING", 2, 0xFFFFD0D0u);
        text_into(fb, SCR_W, 24, 132, "COPY THE DATA FOLDER TO", 2, 0xFFFFFFFFu);
        text_into(fb, SCR_W, 24, 152, DATA_DIR, 2, 0xFFFFFFFFu);
        text_into(fb, SCR_W, 24, 188, "PUT YOUR OWN GAME JAR THERE AS GAME.JAR", 1, 0xFFD0D0FFu);
        text_into(fb, SCR_W, 24, 204, "AND ESC_FONT.BIN NEXT TO IT.", 1, 0xFFD0D0FFu);
        text_into(fb, SCR_W, 24, 232, "SEE README.MD FOR STEPS.", 1, 0xFFD0D0FFu);
        char ec[32]; snprintf(ec, sizeof ec, "ERROR %d", err);
        text_into(fb, SCR_W, 24, 252, ec, 1, 0xFFFF8080u);
        while (running) present(tex);
        vita2d_free_texture(tex);
        vita2d_fini();
        sceKernelExitProcess(0);
        return 0;
    }

    sound_init();
    SceUID at = sceKernelCreateThread("audio", audio_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (at >= 0) sceKernelStartThread(at, 0, NULL);
    if (at < 0) plog("audio thread failed %d", at);

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    int frame = 0;
    uint32_t ms = 0;
    unsigned prev = 0;
    while (running) {
        SceCtrlData pad;
        memset(&pad, 0, sizeof pad);
        sceCtrlPeekBufferPositive(0, &pad, 1);
        EscPad p;
        p.held = map_buttons(pad.buttons);
        p.pressed = map_buttons(pad.buttons & ~prev);
        p.lx = (int)pad.lx - 128;
        p.ly = (int)pad.ly - 128;
        prev = pad.buttons;

        ms = (uint32_t)(sceKernelGetProcessTimeWide() / 1000ull);
        esc_frame(fb, SCR_W, &p, ms);
        present(tex);
        /* the game is over ("Thanks for playing.") or stopped: any of these buttons closes the app */
        if (esc_finished() && (p.pressed & (ESC_B_CROSS | ESC_B_CIRCLE | ESC_B_START))) break;

        frame++;
        if (frame == 1 || frame == 60 || frame == 600) plog("frame %d ok (%u ms)", frame, ms);
    }
    plog("exit");
    vita2d_free_texture(tex);
    vita2d_fini();
    sceKernelExitProcess(0);
    return 0;
}
