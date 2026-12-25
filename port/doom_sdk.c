/* Badge hardware for DOOM: flash, panel, touch, buttons, restart. No Doom headers in here. */
#include "app_config.h"
#include "system/includes.h"
#include "dbi.h"
#include "asm/charge.h"
#include "media/includes.h"
#include "key_driver.h"
#include "doom_hw.h"

extern int tzflash_read(void *buf, u32 len, u32 offset);
extern void get_touch_x_y_status(int32_t *x, int32_t *y, uint8_t *status);
extern volatile u8 g_badge_adkey_kv;
extern u8 get_charge_online_flag(void);
extern void wdt_clear(void);
extern u32 timer_get_ms(void);

int badge_read(uint32_t off, void *dst, uint32_t n)
{
    if (off > DOOM_DATA_ROOM || n > DOOM_DATA_ROOM - off) {
        return -1;
    }
    return tzflash_read(dst, n, DOOM_DATA_ADDR + off) < 0 ? -1 : 0;
}

uint32_t badge_ms(void) { return timer_get_ms(); }
uint32_t badge_us(void) { return jiffies_usec(); }

void badge_sleep(void)
{
    wdt_clear();
    os_time_dly(1);
}

void badge_blit_wait(void) { lcd_wait_busy(); }

void badge_blit(int x, int y, int w, int h, const uint16_t *px)
{
    lcd_wait_busy();
    lcd_set_draw_area(x, x + w - 1, y, y + h - 1);
    lcd_draw_kistart((u8 *)px, x, x + w - 1, y, y + h - 1);
}

int badge_touch(int *x, int *y)
{
    int32_t tx = 0, ty = 0;
    u8 down = 0;
    get_touch_x_y_status(&tx, &ty, &down);
    *x = tx;
    *y = ty;
    return down;
}

int badge_key(void)
{
    u8 k = g_badge_adkey_kv;
    return k == KEY_AD_NUM0 ? 1 : k == KEY_AD_NUM1 ? 2 : 0;
}

void badge_note(const char *msg) { (void)msg; }
int badge_must_stop(void) { return get_charge_online_flag(); }

void badge_restart(void)
{
    lcd_wait_busy();
    cpu_reset();
    while (1) {
    }
}

/* The menu's own memory: it never runs again once DOOM has started, so DOOM needs little of the heap. */
extern void *bg05_lv_pool(u32 *size);
extern void *bg05_lv_pixels(u32 *size);

/* The speaker sits on the chip's own class D output. It is set up here and not when the badge starts, so a fault
 * can only stop DOOM: the menu and the update screen never depend on it. */
extern struct audio_dac_hdl dac_hdl;
extern void audio_dac_initcall(void);       /* audio_setup.c */
#define SOUND_VOL 16384                     /* 0 dB; the loudness is set in doom_sound.c */

static void sound_task(void *priv)
{
    static s16 buf[256];
    (void)priv;
    audio_dac_initcall();
    audio_dac_set_fade_handler(&dac_hdl, NULL, NULL);   /* the stock one follows the phone's volume */
    audio_dac_set_volume(&dac_hdl, 16);
    audio_dac_set_sample_rate(&dac_hdl, 44100);
    audio_dac_start(&dac_hdl);
    audio_dac_channel_start(NULL);
    audio_dac_set_digital_vol(&dac_hdl, SOUND_VOL);
    while (1) {
        badge_mix(buf, ARRAY_SIZE(buf));
        u8 *p = (u8 *)buf;
        int left = sizeof(buf);
        while (left > 0) {
            int n = audio_dac_write(&dac_hdl, p, left);
            if (n > 0) {
                p += n;
                left -= n;
            }
            if (left > 0) {
                os_time_dly(1);             /* 50 ms are waiting to be played, this is 10 */
            }
        }
    }
}

static void doom_task(void *rest)
{
    u32 n;
    lcd_wait_busy();
    doom_run(bg05_lv_pool(&n), bg05_lv_pixels(&n), rest);
}

/* 0 = started (the caller must not touch the menu again), 1 = no game data, 2 = no memory */
int doom_start(void)
{
    u8 h[4] = {0};
    u32 ram, pixels;
    if (badge_read(0, h, sizeof(h)) || memcmp(h, "DMCD", 4)) {
        return 1;
    }
    bg05_lv_pool(&ram);
    bg05_lv_pixels(&pixels);
    if (ram < DOOM_RAM || pixels < 2 * DOOM_PX_BYTES) {
        return 2;
    }
    u8 *rest = malloc(DOOM_REST);
    if (!rest) {
        return 2;
    }
    if (os_task_create(doom_task, rest, 23, 2048, 0, "doom")) {
        free(rest);
        return 2;
    }
    os_task_create(sound_task, NULL, 24, 768, 0, "doom_snd");    /* no memory for it: DOOM without sound */
    return 0;
}
