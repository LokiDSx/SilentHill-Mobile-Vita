/* INK engine (Glu/Daydream, Silent Hill: Orphan 2007 J2ME) - portable core.
 * Clean-room reimplementation based on analysis of the original MIDlet's file formats and
 * script interpreter. Game data is loaded at runtime from the user's own copy. No platform code here. */
#ifndef INK_H
#define INK_H
#include <stdint.h>
#include <stddef.h>

enum { V_NULL = 0, V_INT = 1, V_STR = 2, V_ARR = 3 };
typedef struct Val { int k; int i; const char *s; struct Val *a; int n; } Val;

typedef struct Script {
    char name[40];
    char **str; int nstr;
    int deftype; char *defstr; int defint;
    int propoff[57];                 /* -1 when absent */
    const uint8_t *code; int codelen;
} Script;

/* property ids used by the engine */
enum { P_NAME = 1, P_IMAGE = 3, P_VISIBLE = 5, P_ACTIVE = 6, P_INIT = 7, P_LOOK = 9, P_TALK = 10,
       P_USE = 11, P_TOUCH = 17, P_LABEL = 30, P_CLICK = 32 };

typedef struct Item {
    int type, x, y, w, h, o;
    char *img; int imgnum;           /* default image */
    Script *scr;
    int visible, active;             /* runtime */
    int bx0, by0, bx1, by1;          /* world-space bounds */
    uint32_t atk_t;                  /* next monster attack time (fights) */
} Item;

typedef struct Room { char name[40]; Item *items; int nitems; char **str; int nstr; } Room;
typedef struct Ctx { Script *s; int pc; int state; Item *item; } Ctx;
typedef struct Image { int w, h, ox, oy; uint32_t *px; } Image;

/* data store */
int  ink_init(const char *datadir);            /* loads chunk files + language table; 0 = ok */
const uint8_t *ink_file(const char *name, int *len);
int  ink_nentries(void);
const char *ink_lan(int idx);
Image *ink_image(const char *name, int num);   /* cached; NULL if missing */
Image *ink_load_png(const char *path);          /* loose file; NULL if missing */
Image *ink_image_o(const char *name, int num, int o);   /* with room-file orientation */

/* variables */
const char *var_get(const char *name);
int  var_int(const char *name);
void var_set_str(const char *name, const char *v);
void var_set_int(const char *name, int v);     /* 0 deletes (original semantics) */

/* rooms */
int  game_load_room(const char *name);
Room *game_room(void);
const char *game_room_name(void);
Val  item_prop(Item *it, int pid, Val dflt);
int  item_has(Item *it, int pid);
int  item_hit(Item *it, int wx, int wy);
void room_refresh(void);

/* host interface */
void host_log(const char *fmt, ...);

/* script execution */
int  game_run_prop(Item *it, int pid);         /* 1 if the script paused */
int  game_resume(void);
int  game_paused(void);
int  game_pause_kind(void);                    /* 4 = waiting for dialog, 5 = timed wait */
void game_tick(uint32_t ms);
const char *game_take_room_request(void);
void game_goto(const char *name, int push);
void game_begin_room_init(void);
int  game_run_room_init(void);
void game_back(void);
const char *game_say_text(void);

const char *script_display_name(const char *name);
int  game_save(const char *path);
int  game_restore(const char *path);           /* queues the saved room; call settle afterwards */
int  game_save_exists(const char *path);
void game_reset(void);
uint32_t game_now(void);
extern int g_gun_drawn, g_game_over; extern char g_cursor[40], g_cursor_hover[40];
extern uint32_t g_flash_color, g_flash_until; extern char g_used_item[64]; extern char g_actionkey[12][40];
int  game_run_script(const char *name, int pid);
extern char g_choice_text[8][96], g_choice_title[96]; extern int g_choice_val[8], g_choice_n, g_choice_asking;
void game_answer(int value);
enum { P_USEITEM = 16, P_HIT = 27, P_ATTACK = 29, P_ATKDELAY = 33, P_ANIM = 18, P_ANIM2 = 53,
       P_HOVERIN = 55, P_HOVEROUT = 54, P_TAKE = 10, P_MOUTH = 17 };
int  inv_list(const char **names, int max);

#endif
