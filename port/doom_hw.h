/* What the game needs from the badge. doom_sdk.c implements it on the badge, ../host/host.c on the PC. */
#pragma once
#include <stdint.h>

#define DOOM_DATA_ADDR 0x103000u        /* game data in flash: unused leftovers of the stock firmware */
#define DOOM_DATA_END  0x1CB000u
#define DOOM_DATA_ROOM (DOOM_DATA_END - DOOM_DATA_ADDR)

int  badge_read(uint32_t off, void *dst, uint32_t n);   /* offset into the game data, 0 = ok */
uint32_t badge_ms(void);
uint32_t badge_us(void);
void badge_sleep(void);                                 /* about 10 ms, lets other tasks run */
/* Starts sending a w x h picture. px must stay untouched until the next blit or badge_blit_wait. */
void badge_blit(int x, int y, int w, int h, const uint16_t *px);
void badge_blit_wait(void);
int  badge_touch(int *x, int *y);                       /* 1 while a finger is down */
int  badge_key(void);                                   /* 0 none, 1 or 2 */
int  badge_must_stop(void);                             /* the charger was plugged in */
void badge_note(const char *msg);                       /* the error text, for tests */
void badge_restart(void) __attribute__((noreturn));
void badge_mix(int16_t *out, int n);                    /* doom_sound.c: the next n samples, 44100 Hz mono */

/* Runs the game; never returns. The sizes are DOOM_RAM, 2 * DOOM_PX_BYTES and DOOM_REST. */
#define DOOM_PX_ROWS   192
#define DOOM_PX_BYTES  (16 * DOOM_PX_ROWS * 2)
#define DOOM_CACHE     16384
#define DOOM_BLOCK     (16 * 200)              /* 16 menu columns */
#define DOOM_RAM       45056                   /* the engine's work area, 16-byte aligned */
#define DOOM_REST      (DOOM_CACHE + DOOM_BLOCK)
void doom_run(void *ram, void *pixels, void *rest);
