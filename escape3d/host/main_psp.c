/* PSP entry point for Silent Hill (3D mobile game): display, input, timing, sound thread. */
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <psppower.h>
#include <pspgu.h>
#include <psprtc.h>
#include <pspaudio.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>
#include "host.h"
#include "platform.h"
#include "gles.h"
#include "app.h"
#include "ui.h"

PSP_MODULE_INFO("SilentHill3D", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(1024);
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

#include <malloc.h>
extern char __heap_start__[] __attribute__((weak));
uint32_t mem_free(void) {   /* bytes allocated by malloc so far (heap in use) */
    struct mallinfo mi = mallinfo();
    return (uint32_t)mi.uordblks;
}
static char logpath[300];
void host_log(const char *fmt, ...) {
    if (!logpath[0]) return;
    FILE *f = fopen(logpath, "a"); if (!f) return;
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}
static char fatal_msg[200];
void host_fatal(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(fatal_msg, sizeof fatal_msg, fmt, ap); va_end(ap);
    host_log("FATAL: %s", fatal_msg);
    ui_fatal(fatal_msg);
    while (running) sceDisplayWaitVblankStart();
    sceKernelExitGame();
}
static u64 t0; static u32 res;
uint64_t plat_millis(void) { u64 t; sceRtcGetCurrentTick(&t); return 1300000000000ULL + (t - t0) * 1000ull / res; }
uint32_t host_time_ms(void) { u64 t; sceRtcGetCurrentTick(&t); return (uint32_t)((t - t0) * 1000ull / res); }

#define ABLOCK 1024
static int16_t abuf[2][ABLOCK * 2] __attribute__((aligned(64)));
static int audio_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, ABLOCK, PSP_AUDIO_FORMAT_STEREO);
    if (ch < 0) return 0;
    int k = 0;
    while (running) { snd_render(abuf[k], ABLOCK); sceAudioOutputBlocking(ch, PSP_AUDIO_VOLUME_MAX, abuf[k]); k ^= 1; }
    sceAudioChRelease(ch);
    return 0;
}

static unsigned int __attribute__((aligned(16))) init_list[1024];

int main(int argc, char **argv) {
    int th = sceKernelCreateThread("cb", cb_thread, 0x11, 0xFA0, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
    scePowerSetClockFrequency(333, 333, 166);
    sceRtcGetCurrentTick(&t0); res = sceRtcGetTickResolution();

    char dir[256] = "ms0:/PSP/GAME/SilentHill3D";
    if (argc > 0 && argv[0]) { strncpy(dir, argv[0], sizeof dir - 1); char *s = strrchr(dir, '/'); if (s) *s = 0; }
    snprintf(logpath, sizeof logpath, "%s/log.txt", dir);
    sceIoRemove(logpath);
    host_log("start, folder %s", dir);

    sceGuInit();
    sceGuStart(GU_DIRECT, init_list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, 512);
    sceGuDispBuffer(480, 272, (void *)(512 * 272 * 4), 512);
    sceGuDepthBuffer((void *)(2 * 512 * 272 * 4), 512);
    sceGuOffset(2048 - 240, 2048 - 136);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuClearColor(0xFF000000); sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGuFinish(); sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    ui_init();
    { extern int gu_rotate; gu_rotate = 0; }
    int err = app_init(dir, 272, 453);
    host_log("app_init %d, used %u", err, mem_free());
    if (err) host_fatal("The game files are missing (lib/libJniAdapter.so).");

    int at = sceKernelCreateThread("audio", audio_thread, 0x12, 0x10000, THREAD_ATTR_USER | THREAD_ATTR_VFPU, NULL);
    if (at >= 0) sceKernelStartThread(at, 0, NULL);

    uint32_t next = host_time_ms();
    unsigned prev = 0, acc = 0;
    while (running) {
        SceCtrlData pad; sceCtrlPeekBufferPositive(&pad, 1);
        UiPad p; acc |= pad.Buttons & ~prev; p.held = pad.Buttons; p.pressed = acc; p.lx = (int)pad.Lx - 128; p.ly = (int)pad.Ly - 128; p.motion = 0; p.mx = p.my = p.mz = 0.0f;
        prev = pad.Buttons;
        uint32_t now = host_time_ms();
        if ((int32_t)(now - next) >= 0) {
            next += 50; if ((int32_t)(now - next) > 200) next = now + 50;
            ui_frame(&p);                 /* runs the game frame (or a menu) and draws it */
            acc = 0;
            sceDisplayWaitVblankStart();
            { extern uint32_t be_draw_offset; be_draw_offset = (uint32_t)(uintptr_t)sceGuSwapBuffers(); }
        } else sceDisplayWaitVblankStart();
    }
    sceKernelExitGame();
    return 0;
}
