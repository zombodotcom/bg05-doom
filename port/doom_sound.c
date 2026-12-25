/* DOOM's sound effects: IMA ADPCM at 11025 Hz from flash, mixed to 16 bit mono at 44100 Hz.
 * The engine starts and stops sounds; the audio task (doom_sdk.c, host.c on the PC) calls badge_mix. That
 * task can interrupt the game but not the other way round, so a voice is only switched on when complete. */
#include "s_pcspk.h"
#include "platform.h"
#include "i_sound.h"
#include "sounds.h"
#include "doom_hw.h"
#include "doom_sound.h"
#include "doom_music.h"

#define VOICES 8
#define barrier() __asm__ volatile("" ::: "memory")

typedef struct {
    volatile uint8_t on, vol;
    uint8_t sub;                        /* 0-3, position between two samples */
    int8_t idx;
    int16_t a, b;                       /* the two samples */
    uint32_t pos, left;
} voice_t;
static voice_t voice[VOICES];
static volatile uint8_t gain = SND_LOW; /* off, as recorded, twice as loud */

static const int16_t step_tab[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
    6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t idx_tab[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

static void next(voice_t *v)
{
    v->a = v->b;
    if (!v->left) {                     /* fade the last value out, so that it does not click */
        v->b = (int16_t)(v->b * 3 / 4);
        if (v->b < 64 && v->b > -64)
            v->on = 0;
        return;
    }
    int n = doom_snd_data[v->pos >> 1] >> (v->pos & 1 ? 4 : 0) & 15, st = step_tab[v->idx];
    int d = (st >> 3) + (n & 4 ? st : 0) + (n & 2 ? st >> 1 : 0) + (n & 1 ? st >> 2 : 0);
    d = n & 8 ? v->b - d : v->b + d;
    v->b = (int16_t)(d > 32767 ? 32767 : d < -32768 ? -32768 : d);
    d = v->idx + idx_tab[n & 7];
    v->idx = (int8_t)(d < 0 ? 0 : d > 88 ? 88 : d);
    v->pos++;
    v->left--;
}

static volatile uint8_t music;          /* off until the game starts; then as gain */
#define MUSIC_GAIN 3                    /* against the effects */
_Static_assert(OPL_RATE == 22050, "one music sample for two of the mixer");

/* Most of the tune's energy lies below 60 Hz, which this speaker cannot play. Two filters take it out. */
static void music_block(int32_t *m, int n)
{
    static int32_t l1, l2;
    int g = music * MUSIC_GAIN;
    if (!g) {                           /* the tune waits */
        for (int k = 0; k < n; k++)
            m[k] = 0;
        return;
    }
    music_render(m, n);
    for (int k = 0; k < n; k++) {
        int32_t x = m[k] * 16;
        l1 += (x - l1) >> 5;
        x -= l1;
        l2 += (x - l2) >> 5;
        m[k] = (x - l2) * g / 16;
    }
}

/* n samples, a multiple of 8, 256 at most */
void badge_mix(int16_t *out, int n)
{
    static int32_t m[128], last;
    music_block(m, n / 2);
    for (int k = 0; k < n; k++) {
        int s = 0;
        for (int i = 0; i < VOICES; i++) {
            voice_t *v = &voice[i];
            if (!v->on)
                continue;
            s += (v->a * (4 - v->sub) + v->b * v->sub) / 4 * v->vol / 128;
            if (++v->sub == 4) {
                v->sub = 0;
                next(v);
            }
        }
        int32_t now = m[k >> 1];
        s = s * gain + (k & 1 ? now : (last + now) / 2);
        if (k & 1)
            last = now;
        out[k] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
}

/* ---- the engine's side (i_sound.h). A handle is the channel number. ---- */
static uint8_t clamp_vol(int v) { return (uint8_t)(v < 0 ? 0 : v > 127 ? 127 : v); }

void S_PcsInit(pcs_read_t read, uint32_t sounds, uint32_t n) { (void)read; (void)sounds; (void)n; }
void I_InitSound(boolean use_sfx_prefix) { (void)use_sfx_prefix; }
void I_UpdateSound(void) {}
int  I_GetSfxLumpNum(sfxinfo_t *s) { return (int)(s - S_sfx); }

int I_StartSound(sfxinfo_t *s, int channel, int vol, int sep)
{
    int id = (int)(s - S_sfx);
    (void)sep;
    if (id < 0 || id >= doom_snd_n || !doom_snd[id].n || channel < 0 || channel >= VOICES)
        return -1;
    voice_t *v = &voice[channel];
    v->on = 0;
    barrier();
    v->vol = clamp_vol(vol);
    v->sub = 0;
    v->idx = 0;
    v->a = v->b = 0;
    v->pos = doom_snd[id].off * 2;
    v->left = doom_snd[id].n;
    barrier();
    v->on = 1;
    return channel;
}

void I_StopSound(int h)
{
    if (h >= 0 && h < VOICES)
        voice[h].left = 0;              /* fades out within a few samples */
}

boolean I_SoundIsPlaying(int h) { return h >= 0 && h < VOICES && voice[h].on && voice[h].left; }

void I_UpdateSoundParams(int h, int vol, int sep)
{
    (void)sep;
    if (h >= 0 && h < VOICES)
        voice[h].vol = clamp_vol(vol);
}

void snd_music(int v) { music = (uint8_t)(v < SND_OFF ? SND_OFF : v > SND_HIGH ? SND_HIGH : v); }
void snd_volume(int v) { gain = (uint8_t)(v < SND_OFF ? SND_OFF : v > SND_HIGH ? SND_HIGH : v); }
