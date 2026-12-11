#ifndef SND_TABLE_H
#define SND_TABLE_H
#define SND_COUNT 74
typedef struct { const char *file; int kind; int attr; float vol; int loop; } SndInfo; /* kind: 0 effect, 1 music, 2 boss radio */
extern const SndInfo snd_table[SND_COUNT];
#endif
