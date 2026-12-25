/* Plays DOOM's note list (MUS) on doom_opl.c, by the rules of DOOM 1.9's own driver: which instrument, which
 * voice, how loud. Written after Chocolate Doom's i_oplmusic.c and mus2mid.c (GPL-2). It loops for ever. */
#include "doom_music.h"
#include "doom_music_tab.h"

#ifndef OPL_LOG
#define OPL_LOG(reg, v)
#endif
#define WR(reg, v) do { OPL_LOG(reg, v); opl_write(reg, v); } while (0)
#define VOICES 9
#define PERCUSSION 15
#define MASTER 120                      /* DOOM's music volume, 0-127, here at its maximum */

typedef struct { uint8_t instr, volume, velocity; int8_t bend; } chan_t;
typedef struct {
    const uint8_t *in, *part;           /* instrument (36 bytes) and the half of it that this voice plays (16) */
    uint8_t second, chan, key, note, velocity, car, mod;    /* chan 255: free */
    uint16_t freq;
} mvoice_t;

static chan_t chan[16];
static mvoice_t mv[VOICES];
static uint8_t freed[VOICES], busy[VOICES], nfree, nbusy;   /* both oldest first */
static const uint8_t *pos;              /* 0: not started */
static uint32_t wait;                   /* samples * 140 until the next event */

/* part: modulator {20 60 80 E0 ksl level}, feedback, carrier {20 60 80 E0 ksl level}, unused, note offset 16 bit */
static const uint8_t op_of[VOICES] = {0, 1, 2, 8, 9, 10, 16, 17, 18};

static void volume(int i)
{
    mvoice_t *v = &mv[i];
    const uint8_t *p = v->part;
    int car = 63 - (vol_map[v->velocity] * 2 * (vol_map[chan[v->chan].volume] + 1) >> 9);
    if (car == (v->car & 63))
        return;
    v->car = (uint8_t)(car | (v->car & 0xC0));
    WR(0x43 + op_of[i], v->car);
    if (p[6] & 1 && p[5] != 63) {
        int mod = (p[5] < car ? car : p[5]) | (v->mod & 0xC0);
        if (mod != v->mod) {
            v->mod = (uint8_t)mod;
            WR(0x40 + op_of[i], mod | (p[4] & 0xC0));
        }
    }
}

static void frequency(int i)
{
    mvoice_t *v = &mv[i];
    int note = v->note, f;
    if (!(v->in[0] & 1))
        note += (int16_t)(v->part[14] | v->part[15] << 8);
    while (note < 0)
        note += 12;
    while (note > 95)
        note -= 12;
    f = 64 + 32 * note + chan[v->chan].bend;
    if (v->second)
        f += v->in[2] / 2 - 64;
    if (f < 0)
        f = 0;
    if (f >= 284) {
        int octave = (f - 284) / 384;
        f = freq_curve[(f - 284) % 384 + 284] | (octave > 7 ? 7 : octave) << 10;
    } else {
        f = freq_curve[f];
    }
    if (f != v->freq) {
        WR(0xA0 + i, f & 255);
        WR(0xB0 + i, f >> 8 | 0x20);
        v->freq = (uint16_t)f;
    }
}

static void release(int k)              /* k: place in busy[] */
{
    int i = busy[k];
    WR(0xB0 + i, mv[i].freq >> 8);
    mv[i].chan = 255;
    for (nbusy--; k < nbusy; k++)
        busy[k] = busy[k + 1];
    freed[nfree++] = (uint8_t)i;
}

static void operator(int op, const uint8_t *d, int level)
{
    WR(0x40 + op, level);
    WR(0x20 + op, d[0]);
    WR(0x60 + op, d[1]);
    WR(0x80 + op, d[2]);
    WR(0xE0 + op, d[3]);
}

static void start(int c, const uint8_t *in, int second, int note, int key, int velocity)
{
    if (!nfree)
        return;
    int i = freed[0];
    mvoice_t *v = &mv[i];
    nfree--;
    for (int k = 0; k < nfree; k++)
        freed[k] = freed[k + 1];
    busy[nbusy++] = (uint8_t)i;
    v->chan = (uint8_t)c;
    v->key = (uint8_t)key;
    v->note = (uint8_t)(in[0] & 1 ? in[3] : note);
    if (v->in != in || v->second != second) {
        const uint8_t *p = in + 4 + 16 * second;
        v->in = in;
        v->part = p;
        v->second = (uint8_t)second;
        v->car = p[11] | 63;
        v->mod = p[4] | (p[6] & 1 ? 63 : p[5]);
        operator(0x03 + op_of[i], p + 7, v->car);
        operator(op_of[i], p, v->mod);
        WR(0xC0 + i, p[6]);
    }
    v->velocity = (uint8_t)velocity;
    volume(i);
    v->freq = 0;
    frequency(i);
}

static void note_off(int c, int key)    /* key -1: all of the channel */
{
    for (int k = 0; k < nbusy; k++)
        if (mv[busy[k]].chan == c && (key < 0 || mv[busy[k]].key == key))
            release(k--);
}

static void note_on(int c, int key, int velocity)
{
    int note = key, n = chan[c].instr;
    if (!velocity) {
        note_off(c, key);
        return;
    }
    if (c == PERCUSSION) {
        if (key < 35 || key > 81)
            return;
        n = 128 + key - 35;
        note = 60;
    }
    if (n >= 175 || mus_index[n] == 255)
        return;
    const uint8_t *in = mus_instr + 36 * mus_index[n];
    if (!nfree) {                       /* give up a second half, or the last channel's note */
        int r = 0;
        for (int k = 0; k < nbusy; k++)
            if (mv[busy[k]].second || mv[busy[k]].chan >= mv[busy[r]].chan)
                r = k;
        release(r);
    }
    start(c, in, 0, note, key, velocity);
    if (in[0] & 4)
        start(c, in, 1, note, key, velocity);
}

static void bend(int c, int v)
{
    uint8_t same[VOICES];
    int n = 0, m = 0;
    chan[c].bend = (int8_t)(v / 2 - 64);
    for (int k = 0; k < nbusy; k++) {   /* the driver also moves these voices to the end */
        int i = busy[k];
        if (mv[i].chan == c) {
            frequency(i);
            same[m++] = (uint8_t)i;
        } else {
            busy[n++] = (uint8_t)i;
        }
    }
    for (int k = 0; k < m; k++)
        busy[n + k] = same[k];
}

static void begin(void)
{
    if (!pos) {
        nfree = VOICES;
        for (int i = 0; i < VOICES; i++) {
            freed[i] = (uint8_t)i;
            mv[i].chan = 255;
        }
        opl_init();
        WR(0x01, 0x20);
    }
    while (nbusy)
        release(0);
    for (int c = 0; c < 16; c++)
        chan[c] = (chan_t){0, 100, 127, 0};
    pos = mus_score;
}

static uint32_t events(void)            /* play what is due; returns the ticks (1/140 s) to the next event */
{
    while (1) {
        int b = *pos++, c = b & 15, x, y;
        switch (b >> 4 & 7) {
        case 0: note_off(c, *pos++ & 127); break;
        case 1:
            x = *pos++;
            if (x & 128)
                chan[c].velocity = *pos++ & 127;
            note_on(c, x & 127, chan[c].velocity);
            break;
        case 2: bend(c, *pos++); break;
        case 3:
            x = *pos++;
            if (x == 10 || x == 11)
                note_off(c, -1);
            break;
        case 4:
            x = *pos++;
            y = *pos++ & 127;
            if (x == 0) {
                chan[c].instr = (uint8_t)y;
            } else if (x == 3) {
                chan[c].volume = (uint8_t)(y > MASTER ? MASTER : y);
                for (int i = 0; i < VOICES; i++)
                    if (mv[i].chan == c)
                        volume(i);
            }
            break;
        default:                        /* the end: play it again */
            begin();
            return 1;
        }
        if (b & 128) {
            uint32_t t = 0;
            do {
                x = *pos++;
                t = t * 128 + (x & 127);
            } while (x & 128);
            if (t)
                return t;
        }
    }
}

void music_render(int32_t *out, int n)
{
    if (!pos)
        begin();
    while (n > 0) {
        while (wait < 140 * OPL_BLOCK)
            wait += events() * OPL_RATE;
        int k = (int)(wait / (140 * OPL_BLOCK)) * OPL_BLOCK;
        if (k > n)
            k = n;
        opl_render(out, k);
        wait -= (uint32_t)k * 140;
        out += k;
        n -= k;
    }
}
