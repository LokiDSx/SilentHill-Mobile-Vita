#ifndef SH_APP_H
#define SH_APP_H
enum { GF_STAGENUM, GF_PLAYERTYPE, GF_ISTUTORIAL, GF_ISENDING, GF_CLEARSTAGE, GF_SOUND, GF_CAM_UD, GF_CAM_LR, GF_VIB,
       GF_TRIGGER, GF_SENSITIVITY, GF_ACCEPTING, GF_INTITLE, GF_PLAYTIME, GF_KILLED, GF_HITPER, GF_MOVEDIST,
       GF_RANK0, GF_RANK1, GF_RANK2, GF_RANK3, GF_RANK4, GF_CLEARED_HUMAN };
extern int app_w, app_h;
int  app_init(const char *dir, int w, int h);
void app_start_stage(int stage, int ptype, int tutorial, int ending);
void app_frame(void);
void app_touch(int action, float x, float y);          /* 0 down, 1 up, 2 move; 320x533 game units */
void app_accel(float x, float y, float z);
void app_restart(void);
void app_retry(int yes);
void app_next_stage(void);
void app_return_title(void);
void app_reset_muteki(void);
int  app_take_ui_event(void);
int  app_out_of_bullets(void);
int  gf_get(int k);
void gf_set(int k, int v);
#endif
