/* PS Vita entry point for Silent Hill: The Escape (3D, Android 2010).
 *
 * The shared host layer (escape3d/host) drives the recompiled game library. The triangles are drawn
 * by the GPU backend (src/be_vita.c, vitaGL over GXM) on the full 960x544 screen. When the GPU
 * cannot start, the software renderer (be_soft.c, 480x272 RGBA) takes over and vita2d shows its
 * buffer at 2x. This file also reads SceCtrl and feeds SceAudioOut.
 *
 * Game data lives in ux0:data/SilentHillEscape3D (tools/make_data.py makes it from your APK).
 */
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/ctrl.h>
#include <psp2/audioout.h>
#include <psp2/power.h>
#include <psp2/display.h>
#include <psp2/rtc.h>
#include <psp2/io/stat.h>
#include <psp2/motion.h>
#include <vita2d.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#include "host.h"
#include "platform.h"
#include "app.h"
#include "gles.h"
#include "ui.h"
#include "be_vita.h"

#define DATA_DIR "ux0:data/SilentHillEscape3D"
#define LOG_PATH DATA_DIR "/log.txt"

/* the software framebuffer of be_soft.c, used only when the GPU is not available */
extern uint32_t *soft_fb;
extern int soft_w, soft_h;

static volatile int running = 1;
static int gpu;                       /* 1: the GPU draws the frames */

/* ------------------------------------------------------------------ log */
static char logpath[320];
void host_log(const char *fmt, ...) {
    if (!logpath[0]) return;
    FILE *f = fopen(logpath, "a");
    if (!f) return;
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}
void host_fatal(const char *fmt, ...) {
    char msg[200];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    host_log("FATAL: %s", msg);
    ui_fatal(msg);
}

/* --------------------------------------------------------------- time */
uint32_t host_time_ms(void) { return (uint32_t)(sceKernelGetProcessTimeWide() / 1000ull); }
uint64_t plat_millis(void) { return 1300000000000ULL + host_time_ms(); }

/* memory in use, for the loading messages of the menus */
uint32_t mem_free(void) {
    struct mallinfo mi = mallinfo();
    return (uint32_t)mi.uordblks;
}

/* -------------------------------------------------------------- audio */
#define ABLOCK 1024
static int16_t abuf[2][ABLOCK * 2] __attribute__((aligned(64)));
static int audio_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, ABLOCK, 44100, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) { host_log("audio port failed %d", port); return 0; }
    snd_init();
    int k = 0;
    while (running) {
        snd_render(abuf[k], ABLOCK);
        sceAudioOutOutput(port, abuf[k]);
        k ^= 1;
    }
    sceAudioOutReleasePort(port);
    return 0;
}

/* -------------------------------------------------------------- input */
/* Fire sits on the right trigger: holding R shoots while you hold it. The game's reload (the
 * cylinder on the screen) moves to Triangle so nothing is lost. */
static uint32_t map_buttons(unsigned int b) {
    uint32_t r = 0;
    if (b & SCE_CTRL_UP) r |= P_UP;         if (b & SCE_CTRL_DOWN) r |= P_DOWN;
    if (b & SCE_CTRL_LEFT) r |= P_LEFT;     if (b & SCE_CTRL_RIGHT) r |= P_RIGHT;
    if (b & SCE_CTRL_CROSS) r |= P_CROSS;    if (b & SCE_CTRL_CIRCLE) r |= P_CIRCLE;
    if (b & SCE_CTRL_SQUARE) r |= P_SQUARE;
    if (b & SCE_CTRL_START) r |= P_START;    if (b & SCE_CTRL_SELECT) r |= P_SELECT;
    if (b & SCE_CTRL_LTRIGGER) r |= P_L;
    if (b & SCE_CTRL_RTRIGGER) r |= P_CROSS;   /* fire */
    if (b & SCE_CTRL_TRIANGLE) r |= P_R;       /* reload */
    return r;
}

#define STICK_DEAD 50        /* how far a stick must go before it counts */

/* Motion input: the phone game aims and turns the revolver cylinder by tilting the device.
 * The accelerometer gives gravity in console axes (x right, y up, z out of the screen).  The
 * first good reading fixes which way gravity points down; ui_motion_calib takes the current
 * hold as the level position (game start, Resume, Retry, Next Stage and L).  From the angles
 * from that position the gravity vector the game expects is built, so the game sees the same
 * input as on the phone. */
static int m_sgn, m_ok;
static float m_yaw0, m_pitch0;
static int motion_read(float *gx, float *gy, float *gz, int calib) {
    SceMotionSensorState s;
    if (sceMotionGetSensorState(&s, 1) < 0) return 0;
    float x = s.accelerometer.x, y = s.accelerometer.y, z = s.accelerometer.z;
    float len = sqrtf(x * x + y * y + z * z);
    if (len < 0.05f) return 0;                  /* no reading yet */
    x /= len; y /= len; z /= len;
    if (!m_sgn) m_sgn = (y + z > 0.0f) ? -1 : 1;
    x *= (float)m_sgn; y *= (float)m_sgn; z *= (float)m_sgn;
    float cy = -y; if (cy > 1.0f) cy = 1.0f; if (cy < -1.0f) cy = -1.0f;
    float pitch = asinf(cy), yaw = atan2f(x, -z);
    if (!m_ok || calib) { m_yaw0 = yaw; m_pitch0 = pitch; m_ok = 1; }
    float dy = yaw - m_yaw0, dp = pitch - m_pitch0;
    const float LIM = 0.7f;                     /* about 40 degrees of tilt each way */
    if (dy > LIM) dy = LIM; if (dy < -LIM) dy = -LIM;
    if (dp > LIM) dp = LIM; if (dp < -LIM) dp = -LIM;
    float b = 0.7854f + dp;
    *gx = sinf(dy) * cosf(b); *gy = -sinf(b); *gz = -cosf(dy) * cosf(b);
    return 1;
}

/* --------------------------------------------------------- tiny 5x7 font */
/* only for the "game data missing" screen; the game draws its own text */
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
static void text_into(uint32_t *fb, int w, int h, int x, int y, const char *s, int scale, uint32_t col) {
    for (; *s; s++) {
        char c = *s;
        const uint8_t *g = glyphs[sizeof glyphs / sizeof glyphs[0] - 1].r;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        for (unsigned i = 0; i < sizeof glyphs / sizeof glyphs[0]; i++) if (glyphs[i].c == c) { g = glyphs[i].r; break; }
        for (int r = 0; r < 7; r++) for (int k = 0; k < 5; k++) if (g[r] & (0x10u >> k))
            for (int dy = 0; dy < scale; dy++) for (int dx = 0; dx < scale; dx++) {
                int px = x + k * scale + dx, py = y + r * scale + dy;
                if ((unsigned)px < (unsigned)w && (unsigned)py < (unsigned)h) fb[py * w + px] = col;
            }
        x += 6 * scale;
    }
}

/* -------------------------------------------------------------- display */
/* Shows one picture. With the GPU the frame is already on the screen and only needs the swap;
 * without it, a CPU picture (480x272 RGBA, top row first) goes up through vita2d at 2x. */
static vita2d_texture *soft_tex;
static void show_frame(const uint32_t *fb, int w, int h) {
    if (gpu) { be_vita_showing(fb, w, h); be_vita_present(); return; }
    if (!soft_tex) {
        soft_tex = vita2d_create_empty_texture_format(480, 272, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
        if (!soft_tex) return;
        vita2d_texture_set_filters(soft_tex, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
    }
    uint8_t *dst = (uint8_t *)vita2d_texture_get_datap(soft_tex);
    unsigned stride = vita2d_texture_get_stride(soft_tex);
    for (int y = 0; y < h; y++) memcpy(dst + (size_t)y * stride, fb + (size_t)y * w, (size_t)w * 4);

    vita2d_start_drawing();
    vita2d_clear_screen();
    vita2d_draw_texture_scale(soft_tex, 0.0f, 0.0f, 2.0f, 2.0f);   /* 480x272 -> 960x544 */
    vita2d_end_drawing();
    vita2d_swap_buffers();
}

static int has_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

/* ----------------------------------------------------------------- main */
int main(int argc, char **argv) {
    (void)argc; (void)argv;

    scePowerSetArmClockFrequency(444);
    scePowerSetGpuClockFrequency(222);
    scePowerSetBusClockFrequency(222);

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(DATA_DIR, 0777);
    snprintf(logpath, sizeof logpath, "%s", LOG_PATH);
    remove(LOG_PATH);
    host_log("start, data folder %s", DATA_DIR);

    char libpath[320];
    snprintf(libpath, sizeof libpath, "%s/lib/libJniAdapter.so", DATA_DIR);
    if (!has_file(libpath)) {
        host_log("game data missing: %s", libpath);
        if (!vita2d_init()) { sceKernelExitProcess(0); return 0; }
        vita2d_set_clear_color(0xFF000000);
        static uint32_t msg[480 * 272];
        for (int i = 0; i < 480 * 272; i++) msg[i] = 0xFF200040u;
        text_into(msg, 480, 272, 20, 40, "SILENT HILL: THE ESCAPE 3D", 2, 0xFFFFFFFFu);
        text_into(msg, 480, 272, 20, 76, "GAME DATA MISSING", 2, 0xFFFFD0D0u);
        text_into(msg, 480, 272, 20, 112, "COPY THE DATA FOLDER TO", 1, 0xFFFFFFFFu);
        text_into(msg, 480, 272, 20, 126, DATA_DIR, 1, 0xFFFFFFFFu);
        text_into(msg, 480, 272, 20, 150, "MAKE IT WITH TOOLS/MAKE_DATA.PY", 1, 0xFFD0D0FFu);
        text_into(msg, 480, 272, 20, 164, "FROM YOUR OWN ANDROID APK.", 1, 0xFFD0D0FFu);
        text_into(msg, 480, 272, 20, 188, "THE LOG IS IN", 1, 0xFFD0D0FFu);
        text_into(msg, 480, 272, 20, 202, DATA_DIR "/LOG.TXT", 1, 0xFFD0D0FFu);
        while (running) show_frame(msg, 480, 272);
        vita2d_fini();
        sceKernelExitProcess(0);
        return 0;
    }

    gpu = be_vita_start();
    host_log("renderer: %s", gpu ? "GPU (vitaGL)" : "software");
    if (!gpu) {
        if (!vita2d_init()) { host_log("vita2d_init failed"); sceKernelExitProcess(0); return 0; }
        vita2d_set_clear_color(0xFF000000);
    }

    ui_init();
    int err = app_init(DATA_DIR, 272, 453);
    host_log("app_init %d, used %u bytes", err, mem_free());
    if (err) {
        host_fatal("The game library could not be loaded.");
        static uint32_t msg[480 * 272];
        for (int i = 0; i < 480 * 272; i++) msg[i] = 0xFF200040u;
        text_into(msg, 480, 272, 20, 60, "THE GAME LIBRARY DID NOT LOAD", 2, 0xFFFFFFFFu);
        text_into(msg, 480, 272, 20, 100, "SEE THE LOG FILE:", 1, 0xFFFFFFFFu);
        text_into(msg, 480, 272, 20, 116, DATA_DIR "/LOG.TXT", 1, 0xFFFFFFFFu);
        while (running) show_frame(msg, 480, 272);
        if (!gpu) vita2d_fini();
        sceKernelExitProcess(0);
        return 0;
    }

    SceUID at = sceKernelCreateThread("audio", audio_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (at >= 0) sceKernelStartThread(at, 0, NULL);
    else host_log("audio thread failed %d", at);

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    host_log("motion start %d", sceMotionStartSampling());
    unsigned prev = 0, acc = 0;   /* presses between two 50 ms ticks are kept for the game */
    uint32_t next = host_time_ms();
    int frame = 0;

    while (running) {
        SceCtrlData pad;
        memset(&pad, 0, sizeof pad);
        sceCtrlPeekBufferPositive(0, &pad, 1);
        int lx = (int)pad.lx - 128, ly = (int)pad.ly - 128;
        UiPad p;
        p.held = map_buttons(pad.buttons);
        /* left stick walks and turns the player: the game does that with a drag from the pad below
         * the crosshair, and it reads the four directions */
        if (lx <= -STICK_DEAD) p.held |= P_LEFT; else if (lx >= STICK_DEAD) p.held |= P_RIGHT;
        if (ly <= -STICK_DEAD) p.held |= P_UP;   else if (ly >= STICK_DEAD) p.held |= P_DOWN;
        acc |= p.held & ~prev;
        p.pressed = acc;
        /* right stick aims: the game looks where the "phone" is tilted */
        p.lx = (int)pad.rx - 128;
        p.ly = (int)pad.ry - 128;
        p.motion = 0; p.mx = p.my = p.mz = 0.0f;
        if (motion_read(&p.mx, &p.my, &p.mz, ui_motion_calib)) { p.motion = 1; ui_motion_calib = 0; }
        prev = p.held;

        uint32_t now = host_time_ms();
        if ((int32_t)(now - next) >= 0) {
            next += 50;
            if ((int32_t)(now - next) > 200) next = now + 50;
            uint32_t t0 = host_time_ms();
            ui_frame(&p);                       /* one game tick: input, game or menu, drawing */
            acc = 0;
            uint32_t t1 = host_time_ms();
            if (gpu) be_vita_present();
            else show_frame(soft_fb, soft_w, soft_h);
            frame++;
            if (frame == 1 || frame % 50 == 0) host_log("frame %d, draw %u ms, tick at %u ms", frame, t1 - t0, now);
        } else sceDisplayWaitVblankStart();
    }

    host_log("exit, %d frames", frame);
    running = 0;
    if (!gpu) { vita2d_free_texture(soft_tex); vita2d_fini(); }
    sceKernelExitProcess(0);
    return 0;
}
