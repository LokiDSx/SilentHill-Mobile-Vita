/* PSP entry point: display, input, timing. Game data lives next to EBOOT.PBP. */
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <psppower.h>
#include <pspge.h>
#include <psprtc.h>
#include <pspaudio.h>
#include "sound.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include "game.h"

PSP_MODULE_INFO("SilentHillOrphan", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

static int running = 1;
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
static void fill_buf(uint32_t *b, uint32_t col) { for (int i = 0; i < STRIDE * SCR_H; i++) b[i] = col; }

int main(int argc, char **argv) {
    int th = sceKernelCreateThread("cb", cb_thread, 0x11, 0xFA0, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
    scePowerSetClockFrequency(333, 333, 166);

    char dir[256] = "ms0:/PSP/GAME/SilentHillOrphan";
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

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    int err = ui_init(dir);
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

    int cur = 0, frame = 0;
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
        ui_frame(bufs[draw], STRIDE, &p, ms);
        sceKernelDcacheWritebackAll();
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf(bufs[draw], STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_IMMEDIATE);
        cur = draw;

        frame++;
        if (frame == 1 || frame == 60 || frame == 600) {
            u64 t2; sceRtcGetCurrentTick(&t2);
            plog("frame %d ok (%u ms since start, last frame %u ms)", frame, ms,
                 (unsigned)((t2 - t) * 1000ull / res));
        }
        if (p.pressed & B_CROSS) plog("X pressed at frame %d", frame);
    }
    plog("exit");
    sceKernelExitGame();
    return 0;
}
