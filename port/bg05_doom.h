/* Menu side of DOOM. Included by lvgl_main.c just before badge_menu_build(). */
#pragma once
extern int doom_start(void);
static u8 g_doom_go;

static void bg05_build(void) {}
static void bg05_close(void) { g_doom_go = 0; }
static void bg05_doom_cb(lv_event_t *e) { (void)e; g_doom_go = 1; }

/* Called from the menu loop, outside of the menu's own event handling. */
static void bg05_tick(void)
{
    if (!g_doom_go) { return; }
    g_doom_go = 0;
    int r = doom_start();
    if (r == 0) {
        while (1) { os_time_dly(100); }     /* the game owns the screen; leaving it restarts the badge */
    }
    badge_warn_show(r == 1 ? "NO GAME DATA\nsend it from the PC in\nSettings > Update" : "NOT ENOUGH MEMORY\nrestart the badge");
}
