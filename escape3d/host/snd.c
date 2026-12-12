/* Sound: what SoundMgr.java did with SoundPool and MediaPlayer. Effects are decoded from the game's
 * MP3 files once; music and the boss radio are decoded while they play. Mixed to 44100 Hz stereo. */
#include "host.h"
#include "platform.h"
#include "snd_table.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "ext/minimp3.h"

#ifdef __PSP__
#include <pspkernel.h>
static SceUID sema = -1;
static void lock(void) { if (sema < 0) sema = sceKernelCreateSema("snd", 0, 1, 1, NULL); sceKernelWaitSema(sema, 1, NULL); }
static void unlock(void) { sceKernelSignalSema(sema, 1); }
#elif defined(__vita__)
/* the game thread plays sounds while the audio thread renders them */
#include <psp2/kernel/threadmgr.h>
static SceUID sema = -1;
static void lock(void) { if (sema < 0) sema = sceKernelCreateMutex("snd", 0, 0, NULL); sceKernelLockMutex(sema, 1, NULL); }
static void unlock(void) { sceKernelUnlockMutex(sema, 1); }
#else
static void lock(void) {}
static void unlock(void) {}
#endif

typedef struct { uint8_t *adpcm; int n, rate, ch; } Pcm;             /* decoded effect, IMA ADPCM (4 bits a sample) */
static const int ima_step[89] = { 7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767 };
static const int ima_idx[16] = { -1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8 };
typedef struct { int pred, idx; } Ima;
static int ima_dec(Ima *st, int code) {
    int step = ima_step[st->idx], d = step >> 3;
    if (code & 4) d += step; if (code & 2) d += step >> 1; if (code & 1) d += step >> 2;
    st->pred += (code & 8) ? -d : d;
    if (st->pred > 32767) st->pred = 32767; if (st->pred < -32768) st->pred = -32768;
    st->idx += ima_idx[code]; if (st->idx < 0) st->idx = 0; if (st->idx > 88) st->idx = 88;
    return st->pred;
}
static int ima_enc(Ima *st, int smp) {
    int step = ima_step[st->idx], diff = smp - st->pred, code = 0;
    if (diff < 0) { code = 8; diff = -diff; }
    if (diff >= step) { code |= 4; diff -= step; } if (diff >= step >> 1) { code |= 2; diff -= step >> 1; } if (diff >= step >> 2) code |= 1;
    ima_dec(st, code);    /* keep the encoder in step with the decoder */
    return code;
}
typedef struct {                                                      /* streamed MP3 */
    uint8_t *mp3; int len, pos, loop, playing, id;
    mp3dec_t dec; int16_t buf[MINIMP3_MAX_SAMPLES_PER_FRAME]; int bn, bp, rate, ch;
    uint32_t frac;
} Stream;
typedef struct { int id, active, loop; uint32_t pos, frac; float vol; Ima st; int cur; } Voice;

static Pcm fx[SND_COUNT];
static float cur_vol[SND_COUNT], attr_vol[3] = { 1, 1, 1 }, master = 1;
static int playing_flag[SND_COUNT];
static float lx, ly, lz;
#define NV 16
static Voice voices[NV];
static Stream bgm, radio;
static int inited;

static uint8_t *read_sound(const char *f, int *len) {
    char rel[200]; snprintf(rel, sizeof rel, "res/sound/%s", f);
    return plat_read(rel, len);
}
static void decode_all(int id) {
    int len; uint8_t *m = read_sound(snd_table[id].file, &len); if (!m) return;
    mp3dec_t d; mp3dec_init(&d);
    int cap = 0, n = 0, pos = 0; int16_t *out = NULL; int16_t tmp[MINIMP3_MAX_SAMPLES_PER_FRAME];
    mp3dec_frame_info_t info;
    while (pos < len) {
        int s = mp3dec_decode_frame(&d, m + pos, len - pos, tmp, &info);
        if (!info.frame_bytes) break;
        pos += info.frame_bytes;
        if (!s) continue;
        fx[id].rate = info.hz; fx[id].ch = info.channels;
        if ((n + s) * info.channels > cap) { cap = (n + s) * info.channels * 2 + 4096; out = (int16_t *)realloc(out, cap * 2); }
        /* keep mono: mix stereo down */
        if (info.channels == 2) for (int i = 0; i < s; i++) out[n + i] = (int16_t)((tmp[2 * i] + tmp[2 * i + 1]) / 2);
        else memcpy(out + n, tmp, s * 2);
        n += s;
    }
    free(m);
    uint8_t *a = (uint8_t *)calloc((n + 1) / 2 + 1, 1); Ima st = { 0, 0 };
    for (int i = 0; i < n; i++) { int c = ima_enc(&st, out[i]); a[i >> 1] |= (uint8_t)(i & 1 ? c << 4 : c); }
    free(out);
    fx[id].adpcm = a; fx[id].n = n; fx[id].ch = 1;
}

void snd_init(void) {
    if (inited) return;
    inited = 1;
    for (int i = 0; i < SND_COUNT; i++) {
        cur_vol[i] = snd_table[i].vol;
        if (snd_table[i].file && snd_table[i].kind == 0) decode_all(i);
    }
    master = plat_pref_get("SaveSoundOn") ? 1.0f : 0.0f;
    size_t tot = 0; for (int i = 0; i < SND_COUNT; i++) tot += fx[i].n / 2;
    host_log("sound ready (%u bytes of effects)", (unsigned)tot);
}

static void stream_open(Stream *s, int id) {
    free(s->mp3); memset(s, 0, sizeof *s);
    s->mp3 = read_sound(snd_table[id].file, &s->len);
    if (!s->mp3) return;
    mp3dec_init(&s->dec);
    s->loop = snd_table[id].loop; s->playing = 1; s->id = id;
}
static int stream_next(Stream *s, int16_t *v) {   /* next mono sample at the stream's rate */
    while (s->bp >= s->bn) {
        if (s->pos >= s->len) { if (!s->loop) { s->playing = 0; return 0; } s->pos = 0; }
        mp3dec_frame_info_t info;
        int n = mp3dec_decode_frame(&s->dec, s->mp3 + s->pos, s->len - s->pos, s->buf, &info);
        if (!info.frame_bytes) { s->pos = s->len; if (!s->loop) { s->playing = 0; return 0; } continue; }
        s->pos += info.frame_bytes;
        s->rate = info.hz; s->ch = info.channels;
        if (n && info.channels == 2) for (int i = 0; i < n; i++) s->buf[i] = (int16_t)((s->buf[2 * i] + s->buf[2 * i + 1]) / 2);
        s->bn = n; s->bp = 0;
    }
    *v = s->buf[s->bp];
    return 1;
}

static float mixvol(int id) { return master * attr_vol[snd_table[id].attr] * cur_vol[id]; }

static void start_voice(int id, float vol) {
    if (!fx[id].adpcm) return;
    if (playing_flag[id]) return;          /* a looping effect is already playing */
    lock();
    int k = -1;
    for (int i = 0; i < NV; i++) if (!voices[i].active) { k = i; break; }
    if (k < 0) { uint32_t best = 0; for (int i = 0; i < NV; i++) if (!voices[i].loop && voices[i].pos >= best) { best = voices[i].pos; k = i; } }
    if (k >= 0) {
        voices[k].id = id; voices[k].active = 1; voices[k].loop = snd_table[id].loop; voices[k].pos = 0; voices[k].frac = 0; voices[k].vol = vol;
        voices[k].st.pred = 0; voices[k].st.idx = 0; voices[k].cur = ima_dec(&voices[k].st, fx[id].adpcm[0] & 15);
        if (snd_table[id].loop) playing_flag[id] = 1;
    }
    unlock();
}

void snd_play2d(int id) {
    if (id < 0 || id >= SND_COUNT || !snd_table[id].file) return;
    if (snd_table[id].kind == 1) {
        if (bgm.playing && bgm.id == id) return;
        lock(); stream_open(&bgm, id); unlock();
        return;
    }
    if (snd_table[id].kind == 2) { if (!radio.playing) { lock(); stream_open(&radio, id); unlock(); } return; }
    start_voice(id, 1);
}
void snd_play3d(int id, float x, float y, float z, float factor) {
    if (id < 0 || id >= SND_COUNT || snd_table[id].kind == 1) return;
    float d = sqrtf((lx - x) * (lx - x) + (ly - y) * (ly - y) + (lz - z) * (lz - z));
    if (d > 8.0f) return;
    float v = 1.0f - (int)d * 0.08f * factor; if (v < 0) v = 0;
    start_voice(id, v / (cur_vol[id] > 0 ? cur_vol[id] : 1));
}
void snd_master(float v) { master = v; }
void snd_attr_volume(int a, float v) { if (a >= 0 && a < 3) attr_vol[a] = v; }
void snd_listener(float x, float y, float z) { lx = x; ly = y; lz = z; }
void snd_stop(int id) {
    if (id < 0 || id >= SND_COUNT) return;
    lock();
    if (snd_table[id].kind == 1) bgm.playing = 0;
    else if (snd_table[id].kind == 2) radio.playing = 0;
    else { for (int i = 0; i < NV; i++) if (voices[i].active && voices[i].id == id) voices[i].active = 0; playing_flag[id] = 0; }
    unlock();
}
void snd_fade(float t, int ms, int stop, int id) { (void)ms; (void)stop; snd_volume(t, id); }
void snd_volume(float v, int id) { if (id >= 0 && id < SND_COUNT) cur_vol[id] = v; }
int snd_playing(int id) {
    if (id < 0 || id >= SND_COUNT) return 0;
    if (snd_table[id].kind == 1) return bgm.playing && bgm.id == id;
    if (snd_table[id].kind == 2) return radio.playing;
    return playing_flag[id];
}
static int paused;
void snd_pause_all(int p) { paused = p; }

static int32_t mix[4096];
void snd_render(int16_t *out, int frames) {
    if (frames > 4096) frames = 4096;
    memset(mix, 0, frames * 4);
    if (!inited || paused) { memset(out, 0, frames * 4); return; }
    lock();
    for (int i = 0; i < NV; i++) {
        Voice *v = &voices[i]; if (!v->active) continue;
        const Pcm *p = &fx[v->id];
        int g = (int)(mixvol(v->id) * v->vol * 256);
        uint32_t step = (uint32_t)(((uint64_t)p->rate << 16) / 44100);
        for (int k = 0; k < frames; k++) {
            mix[k] += v->cur * g >> 8;
            v->frac += step;
            for (uint32_t adv = v->frac >> 16; adv; adv--) {
                v->pos++;
                if (v->pos >= (uint32_t)p->n) { if (v->loop) { v->pos = 0; v->st.pred = 0; v->st.idx = 0; } else { v->active = 0; break; } }
                uint8_t b = p->adpcm[v->pos >> 1];
                v->cur = ima_dec(&v->st, v->pos & 1 ? b >> 4 : b & 15);
            }
            v->frac &= 0xFFFF;
            if (!v->active) break;
        }
    }
    Stream *ss[2] = { &bgm, &radio };
    for (int j = 0; j < 2; j++) {
        Stream *s = ss[j]; if (!s->playing) continue;
        int g = (int)(mixvol(s->id) * 256);
        for (int k = 0; k < frames; k++) {
            int16_t smp; if (!stream_next(s, &smp)) break;
            mix[k] += smp * g >> 8;
            uint32_t step = (uint32_t)(((uint64_t)(s->rate ? s->rate : 44100) << 16) / 44100);
            s->frac += step; s->bp += s->frac >> 16; s->frac &= 0xFFFF;
        }
    }
    unlock();
    for (int k = 0; k < frames; k++) {
        int32_t v = mix[k]; if (v > 32767) v = 32767; if (v < -32768) v = -32768;
        out[2 * k] = out[2 * k + 1] = (int16_t)v;
    }
}
