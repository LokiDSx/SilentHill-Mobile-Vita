#include "platform.h"
void snd_init(void) {}
void snd_play2d(int id) { (void)id; }
void snd_play3d(int id, float x, float y, float z, float f) { (void)id; (void)x; (void)y; (void)z; (void)f; }
void snd_master(float v) { (void)v; }
void snd_attr_volume(int a, float v) { (void)a; (void)v; }
void snd_listener(float x, float y, float z) { (void)x; (void)y; (void)z; }
void snd_stop(int id) { (void)id; }
void snd_fade(float t, int ms, int s, int id) { (void)t; (void)ms; (void)s; (void)id; }
void snd_volume(float v, int id) { (void)v; (void)id; }
int snd_playing(int id) { (void)id; return 0; }
void snd_render(short *o, int n) { for (int i = 0; i < 2 * n; i++) o[i] = 0; }
void snd_pause_all(int p) { (void)p; }
