/* A small OPL2, the FM sound chip DOOM's music was written for. It has what DOOM uses: 9 voices of two
 * operators, 4 waveforms, feedback, envelopes, vibrato, tremolo; no rhythm mode. It runs at 22050 Hz, less than
 * half the chip's rate, and moves the envelopes every 4 samples. Checked against Nuked OPL3 (host/opltest.c). */
#include "doom_music.h"

enum { OFF, ATTACK, DECAY, SUSTAIN, RELEASE };
#define SILENT 384                      /* attenuation in 0.1875 dB; nothing is left from here on */

typedef struct {
    uint32_t ph, inc;
    int32_t env;                        /* 16.16, 0-511 */
    uint32_t attack, decay, release;    /* envelope steps per block */
    uint16_t base;                      /* fixed part of the attenuation: level and key scaling */
    uint8_t state, wave, flags, mult, ksl, tl, ar, dr, sl, rr;
} op_t;
typedef struct {
    op_t op[2];
    int16_t p0, p1;                     /* last two outputs of the first operator */
    uint16_t fnum;
    uint8_t block, key, fb, add;
} voice_t;

static voice_t voice[9];
static uint16_t ram_sin[256], ram_exp[256];     /* read for every sample: not from flash */
static uint32_t lfo;                    /* chip samples, 24.8 */

static const uint8_t mults[16] = {1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30};
static const uint8_t ksl_tab[16] = {0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64};
static const uint8_t ksl_shift[4] = {8, 1, 2, 0};

static uint32_t phase_inc(const voice_t *v, const op_t *o, int fnum)
{
    /* the chip: 19 bit phase, 49716 Hz. Here: 32 bits at OPL_RATE, so << 13 and * 49715.9 / 22050 */
    uint32_t p = (((uint32_t)fnum << v->block) >> 1) * o->mult >> 1;
    return p * 18470u;                  /* 8192 * 2.25469 */
}

static uint32_t rate(const uint32_t *tab, int r, int ks)
{
    int i = r * 4 + ks;
    return r ? tab[i > 63 ? 63 : i] : 0;
}

static void update(voice_t *v, op_t *o)
{
    int ks = (v->block << 1 | v->fnum >> 9) >> (o->flags & 0x10 ? 0 : 2);
    int k = ksl_tab[v->fnum >> 6] * 4 - (8 - v->block) * 32;
    o->base = (uint16_t)(o->tl * 4 + ((k < 0 ? 0 : k) >> ksl_shift[o->ksl]));
    o->attack = o->ar == 0 ? 0 : o->ar * 4 + ks >= 60 ? 65536 : rate(opl_attack, o->ar, ks);
    o->decay = rate(opl_decay, o->dr, ks);
    o->release = rate(opl_decay, o->rr, ks);
    o->inc = phase_inc(v, o, v->fnum);
}

void opl_init(void)
{
    for (int i = 0; i < 256; i++) {
        ram_sin[i] = opl_logsin[i];
        ram_exp[i] = opl_exp[i];
    }
}

void opl_write(int reg, int d)
{
    static const int8_t slot[32] = {0, 1, 2, 3, 4, 5, -1, -1, 6, 7, 8, 9, 10, 11, -1, -1, 12, 13, 14, 15, 16, 17,
                                    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int c = reg & 15, group = reg & 0xF0;
    if (group >= 0xA0 && group <= 0xC0) {
        if (c > 8)
            return;
        voice_t *v = &voice[c];
        if (group == 0xC0) {
            v->fb = d >> 1 & 7;
            v->add = d & 1;
            return;
        }
        if (group == 0xA0) {
            v->fnum = (uint16_t)((v->fnum & 0x300) | d);
        } else {
            v->fnum = (uint16_t)((v->fnum & 255) | (d & 3) << 8);
            v->block = d >> 2 & 7;
        }
        update(v, &v->op[0]);
        update(v, &v->op[1]);
        if (group == 0xB0 && (d >> 5 & 1) != v->key) {
            v->key ^= 1;
            for (int i = 0; i < 2; i++) {
                op_t *o = &v->op[i];
                if (v->key) {
                    if (o->state == OFF)
                        o->env = 511 << 16;
                    o->state = ATTACK;
                    o->ph = 0;
                } else if (o->state != OFF) {
                    o->state = RELEASE;
                }
            }
        }
        return;
    }
    int s = slot[reg & 31];
    if (s < 0)
        return;
    voice_t *v = &voice[s / 6 * 3 + s % 3];
    op_t *o = &v->op[s % 6 / 3];
    switch (reg & 0xE0) {
    case 0x20: o->flags = (uint8_t)(d & 0xF0); o->mult = mults[d & 15]; break;
    case 0x40: o->ksl = d >> 6 & 3; o->tl = d & 63; break;
    case 0x60: o->ar = d >> 4 & 15; o->dr = d & 15; break;
    case 0x80: o->sl = d >> 4 & 15; o->rr = d & 15; if (o->sl == 15) o->sl = 31; break;
    case 0xE0: o->wave = d & 3; break;
    default: return;
    }
    update(v, o);
}

/* one envelope step; returns the attenuation */
static int envelope(op_t *o, int trem)
{
    switch (o->state) {
    case OFF:
        return 511;
    case ATTACK:
        o->env -= (int32_t)(((uint64_t)(uint32_t)(o->env + (9 << 15)) * o->attack) >> 16);
        if (o->env < 1 << 16) {
            o->env = 0;
            o->state = DECAY;
        }
        break;
    case DECAY:
        o->env += o->decay;
        if (o->env >= o->sl << 20) {
            if (o->decay)
                o->env = o->sl << 20;
            o->state = SUSTAIN;
        }
        break;
    case SUSTAIN:
        if (o->flags & 0x20)
            break;
        /* fall through */
    case RELEASE:
        o->env += o->release;
    }
    if (o->env >= 504 << 16) {
        if (o->state == RELEASE)
            o->state = OFF;
        o->env = 511 << 16;
    }
    return (o->env >> 16) + o->base + (o->flags & 0x80 ? trem : 0);
}

static inline __attribute__((always_inline)) int wave(int w, uint32_t p, uint32_t att)
{
    uint32_t i = p & 255, a;
    if (p & 256) {
        if (w == 3)
            return 0;
        i ^= 255;
    }
    if (p & 512 && w == 1)
        return 0;
    a = ram_sin[i] + att;
    a = ram_exp[a & 255] >> (a >> 8);
    return p & 512 && !w ? -(int)a : (int)a;
}

void opl_render(int32_t *out, int n)
{
    for (; n > 0; n -= OPL_BLOCK, out += OPL_BLOCK) {
        /* vibrato and tremolo in the shallow setting, as DOOM leaves them */
        lfo += (uint32_t)(OPL_BLOCK * 256 * 2.25469 + 0.5);
        int vib = lfo >> 18 & 7, t = (lfo >> 14) % 210, trem = (t < 105 ? t : 210 - t) >> 4;
        for (int k = 0; k < OPL_BLOCK; k++)
            out[k] = 0;
        for (int c = 0; c < 9; c++) {
            voice_t *v = &voice[c];
            op_t *m = &v->op[0], *o = &v->op[1];
            int am = envelope(m, trem), ao = envelope(o, trem);
            if (ao >= SILENT && (!v->add || am >= SILENT)) {
                v->p0 = v->p1 = 0;
                m->ph += m->inc * OPL_BLOCK;
                o->ph += o->inc * OPL_BLOCK;
                continue;
            }
            uint32_t im = m->inc, io = o->inc;
            if ((m->flags | o->flags) & 0x40 && vib & 3) {
                int r = (v->fnum >> 7 & 7) >> (vib & 1 ? 2 : 1);
                if (vib & 4)
                    r = -r;
                if (m->flags & 0x40)
                    im = phase_inc(v, m, v->fnum + r);
                if (o->flags & 0x40)
                    io = phase_inc(v, o, v->fnum + r);
            }
            uint32_t pm = m->ph, po = o->ph, lm = (uint32_t)am << 3, lo = (uint32_t)ao << 3;
            int p0 = v->p0, p1 = v->p1, fb = v->fb ? 9 - v->fb : 0, wm = m->wave, wo = o->wave, add = v->add;
            int quiet_m = am >= SILENT, quiet_o = ao >= SILENT;
            for (int k = 0; k < OPL_BLOCK; k++) {
                int x = fb ? (p0 + p1) >> fb : 0;
                p0 = p1;
                p1 = quiet_m ? 0 : wave(wm, (pm >> 22) + (uint32_t)x, lm);
                int y = quiet_o ? 0 : wave(wo, (po >> 22) + (add ? 0u : (uint32_t)p1), lo);
                out[k] += add ? p1 + y : y;
                pm += im;
                po += io;
            }
            v->p0 = (int16_t)p0;
            v->p1 = (int16_t)p1;
            m->ph = pm;
            o->ph = po;
        }
    }
}
