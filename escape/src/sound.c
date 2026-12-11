/* Small General-MIDI synth for the game's MIDI cues.
 * Each instrument family the game uses has its own voice model (piano, bells, organ,
 * strings, pads, woodblock/drums, filtered-noise effects), with envelopes, per-voice
 * filters, channel volume/expression (CC7/CC11, used for fades), velocity curve and a
 * small room reverb. One sequence plays at a time, like the original's single Player.
 * sound_play/stop: game thread. sound_render: audio thread (hand-over by counters). */
#include "sound.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* The Escape plays a long multi-voice music loop: on the PSP the synth's per-sample expf calls
   took a third of the CPU, so this copy uses a fast approximation (error about 1e-4) */
static inline float fast_expf(float x) {
    if (x < -80.0f) return 0.0f;
    if (x > 80.0f) x = 80.0f;
    float y = x * 1.442695041f;
    int i = (int)y; if (y < (float)i) i--;
    float f = y - (float)i;
    float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f)));
    union { float f; int32_t i; } u; u.i = (int32_t)((i + 127) << 23);
    return p * u.f;
}
#define expf fast_expf

#define RATE 44100
#define MAXV 24
#define MAXEV 4096
#define TAB 2048

typedef struct { uint32_t at; uint8_t st, a, b; } Ev;

enum { K_PIANO, K_BELL, K_ORGAN, K_STRINGS, K_PAD, K_CHOIR, K_WOOD, K_DRUM, K_NOISE, K_SHOT, K_CLAPS, K_WIND, K_BREATH, K_DEFAULT };

typedef struct {
    int on, ch, note, kind, prog, released;
    float vel, freq, ph1, ph2, ph3, env, lp, bp, hp_z, t;   /* t = seconds since start */
    float atk, dec, sus, rel;                                /* envelope (seconds / level) */
    uint32_t noise; float grain;
} Voice;

static Ev evs[MAXEV]; static int nev, evpos; static uint32_t seq_len, pos;
static int loops_left, playing;
static Voice v[MAXV];
static int chprog[16]; static float chvol[16], chexp[16];
static float sine_tab[TAB];

/* reverb: 4 parallel combs + 2 series allpasses (Schroeder) */
#define NC 4
static const int comb_len[NC] = { 1557, 1617, 1491, 1422 };
static const int ap_len[2] = { 556, 441 };
static float comb_buf[NC][1617], ap_buf[2][556], comb_lp[NC];
static int comb_i[NC], ap_i[2];

static volatile const uint8_t *req_data; static volatile int req_len, req_loops;
static volatile unsigned req_seq, req_stop_seq; static unsigned done_seq, done_stop;
static volatile int master_on = 1;

static inline float sn(float ph) { return sine_tab[(int)(ph * TAB) & (TAB - 1)]; }
static inline float rnd(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return ((*s >> 9) & 0xFFFF) / 32768.0f - 1.0f; }
/* band-limited saw (polyBLEP) */
static inline float saw(float ph, float inc) {
    float s = 2.0f * ph - 1.0f;
    if (ph < inc) { float t = ph / inc; s -= t + t - t * t - 1.0f; }
    else if (ph > 1.0f - inc) { float t = (ph - 1.0f) / inc; s -= t * t + t + t + 1.0f; }
    return s;
}

static uint32_t vlq(const uint8_t *b, int *p, int n) {
    uint32_t v = 0; while (*p < n) { uint8_t c = b[(*p)++]; v = (v << 7) | (c & 127); if (!(c & 128)) break; } return v;
}
static int load(const uint8_t *b, int n) {
    nev = 0; seq_len = 0;
    if (n < 14 || memcmp(b, "MThd", 4)) return -1;
    int ntr = (b[10] << 8) | b[11], div = (b[12] << 8) | b[13];
    if (div <= 0 || (div & 0x8000)) div = 96;
    int p = 8 + ((b[4] << 24) | (b[5] << 16) | (b[6] << 8) | b[7]);
    for (int t = 0; t < ntr && p + 8 <= n; t++) {
        if (memcmp(b + p, "MTrk", 4)) break;
        int len = (b[p+4] << 24) | (b[p+5] << 16) | (b[p+6] << 8) | b[p+7];
        int q = p + 8, end = q + len; if (end > n) end = n;
        double usq = 500000.0, sample = 0; uint8_t rs = 0;
        while (q < end) {
            uint32_t d = vlq(b, &q, end);
            sample += (double)d * usq / div * RATE / 1e6;
            if (q >= end) break;
            uint8_t st = b[q];
            if (st == 0xFF) {
                uint8_t ty = b[q + 1]; q += 2; uint32_t l = vlq(b, &q, end);
                if (ty == 0x51 && l == 3 && q + 3 <= end) usq = (b[q] << 16) | (b[q+1] << 8) | b[q+2];
                q += l; continue;
            }
            if (st == 0xF0 || st == 0xF7) { q++; uint32_t l = vlq(b, &q, end); q += l; continue; }
            if (st & 0x80) { rs = st; q++; }
            if (!rs) break;
            int ty = rs & 0xF0, nd = (ty == 0xC0 || ty == 0xD0) ? 1 : 2;
            uint8_t a = q < end ? b[q] : 0, c = (nd == 2 && q + 1 < end) ? b[q + 1] : 0; q += nd;
            if (nev < MAXEV && (ty == 0x80 || ty == 0x90 || ty == 0xC0 || ty == 0xB0)) {
                evs[nev].at = (uint32_t)sample; evs[nev].st = rs; evs[nev].a = a; evs[nev].b = c; nev++;
            }
            if ((uint32_t)sample > seq_len) seq_len = (uint32_t)sample;
        }
        p = 8 + p + len;
    }
    for (int i = 1; i < nev; i++) { Ev e = evs[i]; int j = i - 1; while (j >= 0 && evs[j].at > e.at) { evs[j + 1] = evs[j]; j--; } evs[j + 1] = e; }
    return 0;
}

/* --------------------------------------------------------- instruments */
static int kind_of(int prog, int ch) {
    if (ch == 9) return K_DRUM;
    if (prog <= 7) return K_PIANO;
    if (prog <= 15) return K_BELL;                    /* celesta, glockenspiel, music box ... */
    if (prog <= 23) return K_ORGAN;
    if (prog >= 40 && prog <= 51) return K_STRINGS;   /* strings, tremolo strings, ensembles */
    if (prog >= 52 && prog <= 54) return K_CHOIR;
    if (prog == 91 || prog == 85) return K_CHOIR;     /* choir pad, voice lead */
    if (prog >= 88 && prog <= 103) return K_PAD;
    if (prog == 112 || prog == 113 || prog == 114) return K_BELL;   /* tinkle bell, agogo, steel drums */
    if (prog == 115) return K_WOOD;                   /* woodblock (knocks, steps) */
    if (prog >= 116 && prog <= 118) return K_DRUM;    /* taiko, melodic tom, synth drum */
    if (prog == 119 || prog == 120) return K_NOISE;   /* reverse cymbal, guitar fret noise */
    if (prog == 121) return K_BREATH;                 /* breath noise */
    if (prog == 122 || prog == 125) return K_WIND;    /* seashore, helicopter */
    if (prog == 126) return K_CLAPS;                  /* applause (used as a crackle texture) */
    if (prog == 127) return K_SHOT;                   /* gunshot */
    return K_DEFAULT;
}
static void set_env(Voice *o) {
    switch (o->kind) {
    case K_PIANO:   o->atk = 0.003f; o->dec = 1.6f;  o->sus = 0.0f;  o->rel = 0.25f; break;
    case K_BELL:    o->atk = 0.002f; o->dec = 1.2f;  o->sus = 0.0f;  o->rel = 0.8f;  break;
    case K_ORGAN:   o->atk = 0.02f;  o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 0.15f; break;
    case K_STRINGS: o->atk = 0.25f;  o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 0.5f;  break;
    case K_PAD:     o->atk = 0.4f;   o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 1.2f;  break;
    case K_CHOIR:   o->atk = 0.3f;   o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 0.8f;  break;
    case K_WOOD:    o->atk = 0.0005f; o->dec = 0.06f; o->sus = 0.0f; o->rel = 0.05f; break;
    case K_DRUM:    o->atk = 0.001f; o->dec = o->prog == 117 ? 1.1f : o->prog == 116 ? 0.8f : 0.35f; o->sus = 0.0f; o->rel = 0.4f; break;
    case K_SHOT:    o->atk = 0.0005f; o->dec = 0.28f; o->sus = 0.0f; o->rel = 0.25f; break;
    case K_NOISE:   o->atk = 0.01f;  o->dec = 0.25f; o->sus = 0.0f;  o->rel = 0.1f;  break;
    case K_BREATH:  o->atk = 0.02f;  o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 0.08f; break;
    case K_WIND:    o->atk = 0.8f;   o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 1.2f;  break;
    case K_CLAPS:   o->atk = 0.01f;  o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 0.15f; break;
    default:        o->atk = 0.01f;  o->dec = 0.0f;  o->sus = 1.0f;  o->rel = 0.2f;  break;
    }
}
static void note_on(int ch, int note, int vel) {
    int k = -1; float quiet = 10.0f;
    for (int i = 0; i < MAXV; i++) if (!v[i].on) { k = i; break; }
    if (k < 0) for (int i = 0; i < MAXV; i++) if (v[i].env < quiet) { quiet = v[i].env; k = i; }
    Voice *o = &v[k]; memset(o, 0, sizeof *o);
    o->on = 1; o->ch = ch; o->note = note; o->prog = chprog[ch];
    o->kind = kind_of(o->prog, ch);
    float vv = vel / 127.0f; o->vel = vv * vv;              /* GM-style velocity curve */
    o->freq = 440.0f * powf(2.0f, (note - 69) / 12.0f);
    o->noise = 0x9E3779B9u ^ (uint32_t)(note * 2654435761u) ^ (uint32_t)(k * 40503u);
    set_env(o);
}
static void note_off(int ch, int note) {
    for (int i = 0; i < MAXV; i++) if (v[i].on && v[i].ch == ch && v[i].note == note && !v[i].released) v[i].released = 1;
}

/* one sample of one voice; returns 0 and frees the voice when it has died away */
static float voice_sample(Voice *o) {
    const float dt = 1.0f / RATE;
    /* envelope */
    if (o->released) {
        o->env *= expf(-dt * 6.9f / (o->rel > 0.001f ? o->rel : 0.001f));
        if (o->env < 0.0003f) { o->on = 0; return 0; }
    } else if (o->t < o->atk) {
        o->env = o->t / o->atk;
    } else if (o->dec > 0) {
        o->env = o->sus + (1.0f - o->sus) * expf(-(o->t - o->atk) * 4.6f / o->dec);
        if (o->sus == 0 && o->env < 0.0003f) { o->on = 0; return 0; }
    } else o->env = o->sus;
    float f = o->freq, inc = f * dt, s = 0, n;
    switch (o->kind) {
    case K_PIANO:   /* fundamental + 2 partials, upper ones decay faster */
        o->ph1 += inc; o->ph2 += inc * 2.001f; o->ph3 += inc * 3.003f;
        s = sn(o->ph1) + 0.45f * sn(o->ph2) * expf(-o->t * 3.0f) + 0.2f * sn(o->ph3) * expf(-o->t * 5.0f);
        s *= 0.6f; break;
    case K_BELL:    /* inharmonic partials */
        o->ph1 += inc; o->ph2 += inc * 2.756f; o->ph3 += inc * 5.404f;
        s = sn(o->ph1) + 0.5f * sn(o->ph2) * expf(-o->t * 2.5f) + 0.25f * sn(o->ph3) * expf(-o->t * 6.0f);
        s *= 0.55f; break;
    case K_ORGAN:   /* drawbar-style additive */
        o->ph1 += inc; o->ph2 += inc * 2.0f; o->ph3 += inc * 4.0f;
        s = 0.32f * sn(o->ph1) + 0.18f * sn(o->ph2) + 0.09f * sn(o->ph3) + 0.07f * sn(o->ph1 * 3.0f);
        break;
    case K_STRINGS: case K_PAD: case K_CHOIR: {
        float vib = 1.0f + 0.004f * sn(o->t * 5.5f);
        o->ph1 += inc * vib; o->ph2 += inc * 1.006f * vib; o->ph3 += inc * 0.994f;
        o->ph1 -= (int)o->ph1; o->ph2 -= (int)o->ph2; o->ph3 -= (int)o->ph3;
        float raw = (saw(o->ph1, inc) + saw(o->ph2, inc) + (o->kind == K_PAD ? sn(o->ph3) : saw(o->ph3, inc))) * 0.33f;
        float cut = o->kind == K_CHOIR ? 0.06f : o->kind == K_PAD ? 0.05f : 0.09f;   /* one-pole low-pass */
        o->lp += cut * (raw - o->lp); s = o->lp * 1.6f;
        if (o->kind == K_CHOIR) {          /* "aah" formant: band-pass around 800 Hz added in */
            o->bp += 0.11f * (o->lp - o->bp - o->hp_z); o->hp_z += 0.11f * o->bp; s = o->lp * 1.1f + o->bp * 1.4f;
        }
        if (o->prog == 44) s *= 0.65f + 0.35f * sn(o->t * 7.5f);   /* tremolo strings */
        break;
    }
    case K_WOOD:    /* hollow knock: two sine modes + click */
        o->ph1 += inc; o->ph2 += inc * 2.52f;
        n = rnd(&o->noise);
        s = 0.8f * sn(o->ph1) + 0.35f * sn(o->ph2) + (o->t < 0.004f ? n * 0.6f : 0);
        break;
    case K_DRUM: {  /* pitch-drop membrane + noise */
        float drop = 1.0f + 1.5f * expf(-o->t * 35.0f);
        float base = o->prog == 116 ? f * 0.35f : f * 0.5f;     /* taiko is deep */
        o->ph1 += base * drop * dt;
        n = rnd(&o->noise); o->lp += 0.2f * (n - o->lp);
        s = sn(o->ph1) * 0.9f + o->lp * 0.5f * expf(-o->t * 25.0f);
        break;
    }
    case K_SHOT: {  /* crack + boom: bright noise burst into a low thump, low-pass closing */
        n = rnd(&o->noise);
        float cut = 0.05f + 0.9f * expf(-o->t * 18.0f);
        o->lp += cut * (n - o->lp);
        o->ph1 += 55.0f * (1.0f + 2.0f * expf(-o->t * 30.0f)) * dt;
        s = o->lp * 1.3f + sn(o->ph1) * 0.8f * expf(-o->t * 9.0f);
        break;
    }
    case K_CLAPS: { /* crackle: random short grains of band-passed noise, pitch sets the band */
        n = rnd(&o->noise);
        if (o->grain <= 0.0005f && (rnd(&o->noise) > 0.9985f)) o->grain = 1.0f;
        o->grain *= 0.9985f;
        float c = 0.02f + f / 6000.0f; if (c > 0.6f) c = 0.6f;
        o->bp += c * (n - o->bp - o->hp_z); o->hp_z += c * o->bp;
        s = o->bp * (0.25f + 2.2f * o->grain);
        break;
    }
    case K_WIND: {  /* slow-breathing filtered noise */
        n = rnd(&o->noise);
        float sweep = 0.015f + 0.02f * (0.5f + 0.5f * sn(o->t * 0.15f));
        o->lp += sweep * (n - o->lp); o->bp += 0.5f * sweep * (o->lp - o->bp);
        s = o->bp * 5.0f * (0.75f + 0.25f * sn(o->t * (o->prog == 125 ? 14.0f : 0.31f)));
        break;
    }
    case K_BREATH: case K_NOISE: {
        n = rnd(&o->noise);
        float c = 0.05f + f / 9000.0f; if (c > 0.7f) c = 0.7f;
        o->bp += c * (n - o->bp - o->hp_z); o->hp_z += c * o->bp;
        s = o->bp * 1.4f;
        if (o->prog == 119) s *= o->t < 1.0f ? o->t : 1.0f;     /* reverse cymbal swell */
        break;
    }
    default:        /* soft triangle-ish */
        o->ph1 += inc; o->ph1 -= (int)o->ph1;
        s = 4.0f * (o->ph1 < 0.5f ? o->ph1 : 1.0f - o->ph1) - 1.0f; s *= 0.6f;
        break;
    }
    if (o->ph1 > 1.0f) o->ph1 -= (int)o->ph1;
    if (o->ph2 > 1.0f) o->ph2 -= (int)o->ph2;
    if (o->ph3 > 1.0f) o->ph3 -= (int)o->ph3;
    o->t += dt;
    return s * o->env * o->vel * chvol[o->ch] * chexp[o->ch];
}

static void start_seq(void) {
    evpos = 0; pos = 0;
    for (int i = 0; i < 16; i++) { chprog[i] = 0; chvol[i] = 100 / 127.0f; chexp[i] = 1.0f; }
}

void sound_init(void) {
    for (int i = 0; i < TAB; i++) sine_tab[i] = sinf(i * 6.2831853f / TAB);
    for (int i = 0; i < 16; i++) { chvol[i] = 100 / 127.0f; chexp[i] = 1.0f; }
}
void sound_play(const uint8_t *mid, int len, int loops) {
    if (!mid || len <= 0) return;
    req_data = mid; req_len = len; req_loops = loops; req_seq++;
}
void sound_stop(void) { req_stop_seq++; }
void sound_enable(int on) { master_on = on; }

static float reverb(float in) {
    float out = 0;
    for (int c = 0; c < NC; c++) {
        float y = comb_buf[c][comb_i[c]];
        comb_lp[c] = y * 0.7f + comb_lp[c] * 0.3f;                 /* damping */
        comb_buf[c][comb_i[c]] = in + comb_lp[c] * 0.78f;
        if (++comb_i[c] >= comb_len[c]) comb_i[c] = 0;
        out += y;
    }
    out *= 0.25f;
    for (int a = 0; a < 2; a++) {
        float b = ap_buf[a][ap_i[a]], y = -out + b;
        ap_buf[a][ap_i[a]] = out + b * 0.5f;
        if (++ap_i[a] >= ap_len[a]) ap_i[a] = 0;
        out = y;
    }
    return out;
}

void sound_render(int16_t *out, int frames) {
    if (req_stop_seq != done_stop) {
        done_stop = req_stop_seq; playing = 0;
        for (int i = 0; i < MAXV; i++) if (v[i].on) v[i].released = 1;   /* let notes ring off */
    }
    if (req_seq != done_seq) {
        done_seq = req_seq;
        if (load((const uint8_t *)req_data, req_len) == 0) {
            loops_left = req_loops; playing = 1;
            for (int i = 0; i < MAXV; i++) if (v[i].on) v[i].released = 1;
            start_seq();
        }
    }
    for (int i = 0; i < frames; i++) {
        if (playing) {
            while (evpos < nev && evs[evpos].at <= pos) {
                Ev *e = &evs[evpos++]; int ty = e->st & 0xF0, ch = e->st & 15;
                if (ty == 0xC0) chprog[ch] = e->a;
                else if (ty == 0xB0) {
                    if (e->a == 7) chvol[ch] = e->b / 127.0f;
                    else if (e->a == 11) chexp[ch] = e->b / 127.0f;
                    else if (e->a == 123 || e->a == 120) for (int k = 0; k < MAXV; k++) if (v[k].ch == ch) v[k].released = 1;
                }
                else if (ty == 0x90 && e->b) note_on(ch, e->a, e->b);
                else if (ty == 0x80 || ty == 0x90) note_off(ch, e->a);
            }
            pos++;
            if (pos >= seq_len) {
                for (int k = 0; k < MAXV; k++) if (v[k].on) v[k].released = 1;
                if (loops_left < 0 || --loops_left > 0) start_seq(); else playing = 0;
            }
        }
        float dry = 0;
        for (int k = 0; k < MAXV; k++) if (v[k].on) dry += voice_sample(&v[k]);
        float wet = reverb(dry * 0.5f);
        float mix = (dry * 0.85f + wet * 0.35f) * 0.9f;
        mix = mix / (1.0f + fabsf(mix) * 0.3f);                    /* gentle soft-clip instead of hard clipping */
        if (mix > 1.0f) mix = 1.0f; if (mix < -1.0f) mix = -1.0f;
        int16_t s = master_on ? (int16_t)(mix * 30000) : 0;
        out[i * 2] = s; out[i * 2 + 1] = s;
    }
}
