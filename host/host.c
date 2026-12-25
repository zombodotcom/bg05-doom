/* Runs the badge's DOOM code on the PC: game data from a file, scripted fingers and buttons, panel into PPM files.
 * Usage: host DOOM.DAT OUTDIR SCRIPT TICKS
 * SCRIPT may be a number instead: random fingers and buttons from that seed.
 * Script lines: <ms> touch X Y | <ms> up | <ms> key N | <ms> shot NAME | <ms> exit (ends the level) | <ms> hurt N */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "doom_hw.h"

static FILE *wav;
static uint32_t wav_n;
static int peak;

/* the engine's own functions, for tests only */
extern void dm_G_ExitLevel(void);
extern void dm_doom_test_hurt(int n);

static uint8_t *data;
static long size;
static uint16_t panel[240][240];
static const uint16_t *flying;          /* picture the panel hardware is still reading */
static uint16_t fly_copy[DOOM_PX_BYTES / 2];
static int fly_n, fly_x, fly_y, fly_w;
static uint32_t now_us, end_ms;
static const char *out;
static int tx, ty, td, key;
static struct { uint32_t ms; char what[8]; char a[32]; int b; } ev[200];
static int nev, cur;
static long reads, bytes, blits, px_sent;
static unsigned seed;
static uint32_t next_rnd;
static uint8_t *guard, *stack;
#define GUARD 65536
#define GAP 4096
#define AT_PX (DOOM_RAM + GAP)
#define AT_REST (AT_PX + 2 * DOOM_PX_BYTES + GAP)
#define HOST_MEM (AT_REST + DOOM_REST)
#define STACK 262144

static void shot(const char *name)
{
    char p[300];
    snprintf(p, sizeof(p), "%s/%s.ppm", out, name);
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); exit(3); }
    fprintf(f, "P6 240 240 255\n");
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 240; x++) {
            int in = (2 * x - 239) * (2 * x - 239) + (2 * y - 239) * (2 * y - 239) <= 240 * 240;
            uint16_t c = panel[y][x];
            uint8_t q[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)((c >> 5 & 63) << 2), (uint8_t)((c & 31) << 3)};
            if (!in) q[0] = q[1] = q[2] = 40;
            fwrite(q, 1, 3, f);
        }
    fclose(f);
}

static void land(void)
{
    if (!flying) return;
    if (memcmp(flying, fly_copy, (size_t)fly_n * 2)) { fprintf(stderr, "FAIL: a picture changed while it was being sent\n"); exit(4); }
    for (int i = 0; i < fly_n; i++) panel[fly_y + i / fly_w][fly_x + i % fly_w] = fly_copy[i];
    flying = NULL;
}

static void finish(const char *how)
{
    for (int i = 0; i < GUARD; i++)
        if (guard[i] != 0xA5 || guard[GUARD + HOST_MEM + i] != 0xA5) { fprintf(stderr, "FAIL: wrote outside its memory (%d)\n", i); exit(6); }
    for (int i = 0; i < GAP; i++)
        if (guard[GUARD + DOOM_RAM + i] != 0xA5 || guard[GUARD + AT_REST - GAP + i] != 0xA5) { fprintf(stderr, "FAIL: wrote past one of its areas (%d)\n", i); exit(6); }
    if (wav) {
        uint32_t h[11] = {0x46464952, 36 + wav_n * 2, 0x45564157, 0x20746D66, 16, 0x00010001, 44100, 88200, 0x00100002, 0x61746164, wav_n * 2};
        rewind(wav); fwrite(h, 44, 1, wav); fclose(wav);
    }
    printf("sound peak %d; ", peak);
    int s = 0;
    while (s < STACK && stack[s] == 0x5A) s++;
    printf("%s at %u ms: %ld flash reads (%ld KB), %ld pictures, %ld KB to the panel, stack %d B\n", how, now_us / 1000,
           reads, bytes / 1024, blits, px_sent / 512, STACK - s);
    exit(0);
}

static unsigned rnd(void) { seed = seed * 1103515245u + 12345u; return seed >> 16; }

static void sound(void)                 /* what the audio task would have played until now */
{
    while (wav_n < (uint64_t)now_us * 441 / 10000) {
        int16_t b[256 + 2];
        b[256] = b[257] = 0x5A5A;
        badge_mix(b, 256);
        if (b[256] != 0x5A5A || b[257] != 0x5A5A) { fprintf(stderr, "FAIL: mixer\n"); exit(8); }
        for (int i = 0; i < 256; i++) { int a = abs(b[i]); if (a > peak) peak = a; }
        if (wav) fwrite(b, 2, 256, wav);
        wav_n += 256;
    }
}

static void step(uint32_t us)
{
    now_us += us;
    sound();
    if (seed && now_us / 1000 >= next_rnd) {
        next_rnd = now_us / 1000 + 30 + rnd() % 700;
        switch (rnd() % 8) {
        case 0: key = 2; break;
        case 1: key = rnd() % 4 ? 0 : 1; if (key) next_rnd = now_us / 1000 + 200; break;
        case 2: td = 0; break;
        case 3: key = 0; break;
        default: td = 1; tx = rnd() % 240; ty = rnd() % 240; break;
        }
        if (key == 1 && rnd() % 2) key = 0;
    }
    while (cur < nev && now_us / 1000 >= ev[cur].ms) {
        if (!strcmp(ev[cur].what, "touch")) { td = 1; tx = atoi(ev[cur].a); ty = ev[cur].b; }
        else if (!strcmp(ev[cur].what, "up")) td = 0;
        else if (!strcmp(ev[cur].what, "key")) key = atoi(ev[cur].a);
        else if (!strcmp(ev[cur].what, "exit")) dm_G_ExitLevel();
        else if (!strcmp(ev[cur].what, "hurt")) dm_doom_test_hurt(atoi(ev[cur].a));
        else if (!strcmp(ev[cur].what, "shot")) { land(); shot(ev[cur].a); }
        cur++;
    }
    if (now_us / 1000 >= end_ms) {
        land(); shot("end"); finish("OK: ran to the end,");
    }
}

int badge_read(uint32_t off, void *d, uint32_t n)
{
    if (off + n > DOOM_DATA_ROOM) return -1;
    memset(d, 0xFF, n);
    if ((long)off < size) memcpy(d, data + off, (long)(off + n) <= size ? n : (uint32_t)(size - off));
    reads++; bytes += n;
    return 0;
}
uint32_t badge_ms(void) { step(2); return now_us / 1000; }
uint32_t badge_us(void) { return now_us; }
void badge_sleep(void) { step(10000); }
void badge_blit_wait(void) { land(); }
void badge_blit(int x, int y, int w, int h, const uint16_t *px)
{
    land();
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > 240 || y + h > 240 || w * h * 2 > DOOM_PX_BYTES || (x | y | w | h) & 1) {
        fprintf(stderr, "FAIL: picture %d,%d %dx%d\n", x, y, w, h); exit(5);
    }
    flying = px; fly_n = w * h; fly_x = x; fly_y = y; fly_w = w;
    memcpy(fly_copy, px, (size_t)fly_n * 2);
    blits++; px_sent += fly_n;
    step((uint32_t)fly_n / 3);          /* about 48 Mbit/s */
}
int badge_touch(int *x, int *y) { *x = tx; *y = ty; return td; }
int badge_key(void) { return key; }
static char note[120];
void badge_note(const char *m) { snprintf(note, sizeof(note), "%s", m); }
int badge_must_stop(void) { return 0; }
void badge_restart(void) { land(); shot("restart"); if (note[0]) { fprintf(stderr, "FAIL: error screen \"%s\" at %u ms\n", note, now_us / 1000); exit(7); } finish("RESTART"); while (1) {} }

static void *run_mem;
static void run(void) { doom_run(run_mem, (char *)run_mem + AT_PX, (char *)run_mem + AT_REST); }

int main(int c, char **v)
{
    if (c < 5) return 2;
    FILE *f = fopen(v[1], "rb");
    if (!f) { perror(v[1]); return 2; }
    fseek(f, 0, SEEK_END); size = ftell(f); rewind(f);
    data = malloc((size_t)size + 1);
    if (fread(data, 1, (size_t)size, f) != (size_t)size) return 2;
    fclose(f);
    out = v[2]; end_ms = (uint32_t)atoi(v[4]);
    if (v[3][0] >= '0' && v[3][0] <= '9') seed = (unsigned)atoi(v[3]);
    else if ((f = fopen(v[3], "r"))) {
        while (nev < 200 && fscanf(f, "%u %7s", &ev[nev].ms, ev[nev].what) == 2) {
            char line[80] = "";
            if (!fgets(line, sizeof(line), f)) line[0] = 0;
            sscanf(line, "%31s %d", ev[nev].a, &ev[nev].b);
            nev++;
        }
        fclose(f);
    }
    if (!seed) { char p[300]; snprintf(p, sizeof(p), "%s/sound.wav", v[2]); wav = fopen(p, "wb"); fseek(wav, 44, SEEK_SET); }
    guard = aligned_alloc(16, 2 * GUARD + HOST_MEM);
    memset(guard, 0xA5, 2 * GUARD + HOST_MEM);
    run_mem = guard + GUARD;
    stack = malloc(STACK);
    memset(stack, 0x5A, STACK);
    static ucontext_t a, b;
    getcontext(&b);
    b.uc_stack.ss_sp = stack;
    b.uc_stack.ss_size = STACK;
    makecontext(&b, run, 0);
    swapcontext(&a, &b);
    return 9;
}
