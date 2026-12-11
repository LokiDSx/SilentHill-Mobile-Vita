#ifndef SH_PLATFORM_H
#define SH_PLATFORM_H
#include <stdint.h>

/* files, pictures and text for the game (plat.c) */
void plat_set_dir(const char *dir);
uint8_t *plat_read(const char *rel, int *len);                      /* whole file from the data folder */
uint8_t *plat_load_resource(const char *name, const char *path, int *len, int info[4]);
uint8_t *plat_image_texture(const char *name, int *len, int info[4]);
uint8_t *plat_text_texture(const char *key, float line_h, float w, float h, const char *align, float size,
                           int *len, int info[4], int *lines);
int  plat_pref_get(const char *key);
void plat_pref_set(const char *key, int v);
uint64_t plat_millis(void);
const char *const *plat_text_lines(const char *key, int *n);        /* English text for a key */

enum { UI_PAUSE = 1, UI_GAMEOVER, UI_RESULT, UI_TITLE };
void plat_ui_event(int ev);

/* sound (snd.c) */
void snd_init(void);
void snd_play2d(int id);
void snd_play3d(int id, float x, float y, float z, float factor);
void snd_master(float v);
void snd_attr_volume(int attr, float v);
void snd_listener(float x, float y, float z);
void snd_stop(int id);
void snd_fade(float target, int ms, int stop, int id);
void snd_volume(float v, int id);
int  snd_playing(int id);
void snd_render(int16_t *out, int frames);                          /* stereo 44100 Hz */
void snd_pause_all(int paused);
#endif
