#ifndef SOUND_H
#define SOUND_H
#include <stdint.h>
void sound_init(void);
void sound_play(const uint8_t *mid, int len, int loops);   /* loops: 1 = once, -1 = forever */
void sound_stop(void);
void sound_enable(int on);
void sound_render(int16_t *out, int frames);               /* stereo, 44100 Hz */
#endif
