#ifndef SH_GLES_H
#define SH_GLES_H
#include <stdint.h>

typedef struct { float x, y, z, u, v, c[4]; } Vtx;           /* eye-space position, texcoord, colour */
typedef struct {
    int used, w, h, has_alpha, dirty;
    int min, mag, wrap_s, wrap_t;
    uint32_t *px;                                            /* RGBA8888 (R in the low byte) */
    void *be;                                                /* backend data */
} Tex;
typedef struct { float amb[4], dif[4], spe[4], pos[4], spot_dir[3], spot_exp, spot_cut, att[3]; } Light;
typedef struct {
    int vp_w, vp_h;
    int cull, lighting, color_material, fog, depth_test, alpha_test, blend, scissor, texture_2d, light_on[8];
    uint32_t blend_src, blend_dst, cull_face, front_face;
    int depth_mask;
    int sc[4];
    float clear[4];
    int fog_mode; float fog_start, fog_end, fog_density, fog_color[4];
    float model_amb[4], mat_amb[4], mat_dif[4], mat_spe[4], mat_emi[4], shininess;
    Light light[8];
    int tex_env; float tex_env_col[4];
    Tex *tex;                                                /* texture for the current draw (NULL: none) */
    float proj[16];                                          /* projection for the current draw */
} GlState;
extern GlState gs;

void gles_init(int w, int h);
Tex *gl_tex(int id);

/* backend */
void be_init(int w, int h);
void be_clear(uint32_t mask);
void be_draw(int mode, const Vtx *v, int n);
void be_tex_upload(Tex *t);
void be_tex_free(Tex *t);
void be_frame_begin(void);
void be_frame_end(void);
void be_game_frame(void);              /* after a game frame: keep or restore its picture */
#endif
