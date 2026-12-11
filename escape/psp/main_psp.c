/* PSP entry point: display, input, timing. Game data lives next to EBOOT.PBP. */
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <psppower.h>
#include <pspge.h>
#include <psprtc.h>
#include <pspaudio.h>
#include <pspgu.h>
#include "sound.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include "esc_host.h"
#define SCR_W 480
#define SCR_H 272
#define B_CROSS ESC_B_CROSS
typedef EscPad Pad;

PSP_MODULE_INFO("SilentHillEscape", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

static int running = 1;
extern uint32_t (*esc_clock_us)(void);
extern uint32_t (*midp_clock)(void); extern uint32_t midp_t_text, midp_t_gc, midp_t_blit, midp_t_fill, midp_n_blit, midp_px_blit;
extern uint32_t esc_t_vm, esc_t_blit, esc_t_panel, esc_n_iter;
static uint32_t clock_us(void) { u64 t; sceRtcGetCurrentTick(&t); return (uint32_t)t; }
static int exit_cb(int a, int b, void *c) { (void)a; (void)b; (void)c; running = 0; return 0; }
static int cb_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int id = sceKernelCreateCallback("exit", exit_cb, NULL);
    sceKernelRegisterExitCallback(id);
    sceKernelSleepThreadCB();
    return 0;
}

/* progress log next to the EBOOT: opened and closed each time so it survives a crash */
static char logpath[300];
static void plog(const char *fmt, ...) {
    if (!logpath[0]) return;
    FILE *f = fopen(logpath, "a"); if (!f) return;
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

#define STRIDE 512

/* audio thread: renders the synth in blocks and feeds the PSP's hardware channel */
#define ABLOCK 1024
static int16_t abuf[2][ABLOCK * 2] __attribute__((aligned(64)));
static int audio_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, ABLOCK, PSP_AUDIO_FORMAT_STEREO);
    if (ch < 0) { plog("audio channel failed %d", ch); return 0; }
    int k = 0;
    while (running) {
        sound_render(abuf[k], ABLOCK);
        sceAudioOutputBlocking(ch, PSP_AUDIO_VOLUME_MAX, abuf[k]);
        k ^= 1;
    }
    sceAudioChRelease(ch);
    return 0;
}
#define B_UP ESC_B_UP
#define B_DOWN ESC_B_DOWN
#define B_LEFT ESC_B_LEFT
#define B_RIGHT ESC_B_RIGHT
#define B_CIRCLE ESC_B_CIRCLE
#define B_TRI ESC_B_TRI
#define B_SQUARE ESC_B_SQUARE
#define B_START ESC_B_START
#define B_SELECT ESC_B_SELECT
#define B_L ESC_B_L
#define B_R ESC_B_R
static uint32_t map_buttons(unsigned b) {
    uint32_t r = 0;
    if (b & PSP_CTRL_UP) r |= B_UP;       if (b & PSP_CTRL_DOWN) r |= B_DOWN;
    if (b & PSP_CTRL_LEFT) r |= B_LEFT;   if (b & PSP_CTRL_RIGHT) r |= B_RIGHT;
    if (b & PSP_CTRL_CROSS) r |= B_CROSS; if (b & PSP_CTRL_CIRCLE) r |= B_CIRCLE;
    if (b & PSP_CTRL_TRIANGLE) r |= B_TRI; if (b & PSP_CTRL_SQUARE) r |= B_SQUARE;
    if (b & PSP_CTRL_START) r |= B_START; if (b & PSP_CTRL_SELECT) r |= B_SELECT;
    if (b & PSP_CTRL_LTRIGGER) r |= B_L;  if (b & PSP_CTRL_RTRIGGER) r |= B_R;
    return r;
}
/* scaling the phone screen with the graphics chip (bilinear, free for the CPU) */
static unsigned int __attribute__((aligned(16))) dlist[4096];
typedef struct { unsigned short u, v; short x, y, z; } Vtx;
static void gu_draw_screen(int buf_index, int vertical) {
    static Vtx __attribute__((aligned(16))) v[2][4];
    Vtx *q = v[buf_index];
    if (vertical) {         /* phone x runs down the PSP screen, phone y from right to left */
        const short X0 = (480 - 362) / 2, X1 = X0 + 362;
        Vtx a[4] = { { 0, 320, X0, 0, 0 }, { 0, 0, X1, 0, 0 }, { 240, 320, X0, 272, 0 }, { 240, 0, X1, 272, 0 } };
        memcpy(q, a, sizeof a);
    } else {
        const short X0 = (480 - 204) / 2, X1 = X0 + 204;
        Vtx a[4] = { { 0, 0, X0, 0, 0 }, { 240, 0, X1, 0, 0 }, { 0, 320, X0, 272, 0 }, { 240, 320, X1, 272, 0 } };
        memcpy(q, a, sizeof a);
    }
    sceKernelDcacheWritebackRange(q, sizeof(Vtx) * 4);
    sceGuStart(GU_DIRECT, dlist);
    sceGuDrawBufferList(GU_PSM_8888, (void *)(uintptr_t)(buf_index * STRIDE * SCR_H * 4), STRIDE);
    sceGuScissor(0, 0, SCR_W, SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_BLEND);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    /* the texture buffer width must be a power of two: copy the 240-wide phone screen into a 256-wide one */
    static uint32_t __attribute__((aligned(64))) tex[256 * 320];
    const uint32_t *src = esc_screen();
    for (int y = 0; y < 320; y++) memcpy(&tex[y * 256], &src[y * 240], 240 * 4);
    sceKernelDcacheWritebackRange(tex, sizeof tex);
    sceGuTexImage(0, 256, 512, 256, tex);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    sceGuTexFlush();
    sceGuDrawArray(GU_TRIANGLE_STRIP, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 4, 0, q);
    sceGuFinish();
    sceGuSync(0, 0);
}

static void fill_buf(uint32_t *b, uint32_t col) { for (int i = 0; i < STRIDE * SCR_H; i++) b[i] = col; }

int main(int argc, char **argv) {
    int th = sceKernelCreateThread("cb", cb_thread, 0x11, 0xFA0, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
    scePowerSetClockFrequency(333, 333, 166);

    char dir[256] = "ms0:/PSP/GAME/SilentHillEscape";
    if (argc > 0 && argv[0]) {
        strncpy(dir, argv[0], sizeof dir - 1);
        char *s = strrchr(dir, '/'); if (s) *s = 0;
    }
    snprintf(logpath, sizeof logpath, "%s/log.txt", dir);
    sceIoRemove(logpath);
    plog("start, folder: %s", dir);

    /* draw through the CPU cache (much faster than uncached VRAM); the cache is written back
       to VRAM before each frame is shown */
    uint32_t *vram = (uint32_t *)(0x04000000u | ((uint32_t)sceGeEdramGetAddr() & 0x0FFFFFFFu));
    uint32_t *bufs[2] = { vram, vram + STRIDE * SCR_H };
    sceDisplaySetMode(0, SCR_W, SCR_H);

    /* dark blue = loading */
    fill_buf(bufs[0], 0xFF401808);
    sceKernelDcacheWritebackAll();
    sceDisplaySetFrameBuf(bufs[0], STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
    plog("display ok");

    sceGuInit();
    sceGuStart(GU_DIRECT, dlist);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, STRIDE);
    sceGuDispBuffer(SCR_W, SCR_H, (void *)(STRIDE * SCR_H * 4), STRIDE);
    sceGuOffset(2048 - SCR_W / 2, 2048 - SCR_H / 2);
    sceGuViewport(2048, 2048, SCR_W, SCR_H);
    sceGuScissor(0, 0, SCR_W, SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuFinish();
    sceGuSync(0, 0);
    sceGuDisplay(GU_TRUE);
    sceDisplaySetFrameBuf(bufs[0], STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
    plog("gu ok");

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    esc_clock_us = clock_us;
    int err = esc_init(dir);
    plog("ui_init returned %d", err);
    if (err != 0) {
        /* data missing: red screen, wait for exit */
        fill_buf(bufs[0], 0xFF0000AA);
        sceKernelDcacheWritebackAll();
        while (running) sceDisplayWaitVblankStart();
        sceKernelExitGame();
        return 0;
    }

    sound_init();
    int at = sceKernelCreateThread("audio", audio_thread, 0x12, 0x10000, THREAD_ATTR_USER | THREAD_ATTR_VFPU, NULL);
    if (at >= 0) sceKernelStartThread(at, 0, NULL);
    plog("audio thread %d", at);

    int cur = 0, frame = 0, panel_mode[2] = { -1, -1 };
    unsigned prev = 0;
    u64 t0; sceRtcGetCurrentTick(&t0);
    u32 res = sceRtcGetTickResolution();
    while (running) {
        SceCtrlData pad; sceCtrlPeekBufferPositive(&pad, 1);
        Pad p;
        p.held = map_buttons(pad.Buttons);
        p.pressed = map_buttons(pad.Buttons & ~prev);
        p.lx = (int)pad.Lx - 128; p.ly = (int)pad.Ly - 128;
        prev = pad.Buttons;
        u64 t; sceRtcGetCurrentTick(&t);
        uint32_t ms = (uint32_t)((t - t0) * 1000ull / res);

        /* draw into the buffer that is NOT on screen, then show it at the next vblank */
        int draw = cur ^ 1;
        esc_step(&p, ms);
        int vert = esc_vertical();
        /* the side panel is the same every frame: drawn once into each buffer (again after a view change) */
        if (panel_mode[draw] != vert) { esc_panel(bufs[draw], STRIDE); panel_mode[draw] = vert; }
        uint32_t tb = clock_us();
        sceKernelDcacheWritebackAll();                       /* panel and the phone screen texture */
        gu_draw_screen(draw, vert);
        esc_t_blit += clock_us() - tb;
        if (esc_finished()) {                                /* goodbye text over the picture: written uncached */
            uint32_t *unc = (uint32_t *)((uintptr_t)bufs[draw] | 0x40000000u);
            esc_overlay(unc, STRIDE);
            panel_mode[draw] = -1;
        }
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf(bufs[draw], STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_IMMEDIATE);
        cur = draw;

        frame++;
        if (frame == 1 || frame == 120 || frame == 1200 || frame == 3600) {
            u64 t2; sceRtcGetCurrentTick(&t2);
            plog("frame %d ok (%u ms since start, last frame %u ms) vm %u panel %u blit %u us/frame, %u iter", frame, ms,
                 (unsigned)((t2 - t) * 1000ull / res), esc_t_vm / 120, esc_t_panel / 120, esc_t_blit / 120, esc_n_iter);
            esc_t_vm = esc_t_panel = esc_t_blit = esc_n_iter = 0;
        }
        if (esc_finished() && (p.pressed & (B_CROSS | B_CIRCLE | B_START))) break;   /* "Thanks for playing." -> back to XMB */
    }
    plog("exit");
    sceKernelExitGame();
    return 0;
}
