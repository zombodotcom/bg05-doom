#pragma once
#include <stdint.h>
/* doom_music.c */
void music_render(int32_t *out, int n);     /* the next n samples, OPL_RATE Hz; n is a multiple of OPL_BLOCK */

/* doom_opl.c */
#define OPL_RATE 22050
#define OPL_BLOCK 4
void opl_init(void);
void opl_write(int reg, int v);
void opl_render(int32_t *out, int n);

/* doom_tune.c, made by gen_music.py */
extern const uint8_t mus_score[], mus_index[175], mus_instr[];
extern const uint32_t opl_decay[64], opl_attack[64];
extern const uint16_t opl_logsin[256], opl_exp[256];
