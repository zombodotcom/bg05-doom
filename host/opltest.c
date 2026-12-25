/* PC check of the music: plays the tune on doom_opl.c and on Nuked OPL3 (opl3.c, Chocolate Doom), writes both as
 * 16 bit mono: ours.raw at 22050 Hz, nuked.raw at 49716 Hz. Usage: opltest SECONDS */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "opl3.h"
static opl3_chip chip;
static long writes;
static unsigned done;
static double sec;
static FILE *fn;
static void nuked_to(double t)
{
    for (; done < t * 49715.9; done++) { Bit16s b[2]; OPL3_Generate(&chip, b); fwrite(b, 2, 1, fn); }
}
static void logged(int r, int v) { writes++; if (fn) { nuked_to(sec); OPL3_WriteReg(&chip, r, v); if ((r & 0xF0) == 0xB0) nuked_to(done / 49715.9 + 2 / 49715.9); } }
#define OPL_LOG(r, v) logged(r, v)
#include "doom_music.c"
int main(int c, char **a)
{
    int n = atoi(a[1]) * OPL_RATE / 4 * 4;
    int32_t b[4];
    OPL3_Reset(&chip, 49716);
    fn = c > 2 ? 0 : fopen("nuked.raw", "wb");
    FILE *fo = fopen(c > 2 ? "/dev/null" : "ours.raw", "wb");
    clock_t t0 = clock();
    int peak = 0;
    for (int i = 0; i < n; i += 4) {
        sec = (double)i / OPL_RATE;
        music_render(b, 4);
        for (int k = 0; k < 4; k++) { int16_t s = b[k] > 32767 ? 32767 : b[k] < -32768 ? -32768 : b[k]; fwrite(&s, 2, 1, fo); if (abs(b[k]) > peak) peak = abs(b[k]); }
    }
    printf("%ld register writes, peak %d, %.3f s of CPU for %s s\n", writes, peak, (double)(clock() - t0) / CLOCKS_PER_SEC, a[1]);
}
