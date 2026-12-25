/* The badge's screen, storage, time and controls for the Doom engine (GPL-2.0-or-later, as the engine).
 *
 * The engine draws 320 x 240: the 3D view in rows 0-199, a message line, the status bar in rows 208-239.
 * The panel is a 240 x 240 circle:
 *   view         rows 8-199 at full size in panel rows 0-191, 40 columns cut off left and right
 *   status bar   half size in panel rows 192-207, where the circle is still 160 wide
 *   under it     health and ammo again in readable letters
 *   menus        full size in the place of the view, a little lower
 *   end of level three quarters size, so that the whole width fits
 */
#include "doomdef.h"
#include "doomstat.h"
#include "d_main.h"
#include "m_menu.h"
#include "r_state.h"
#include "s_sound.h"

#include "dmc_dji.h"
#include "dmc_fw.h"
#include "extents.h"
#include "fat12.h"
#include "fat_write.h"
#include "fe.h"
#include "lcd.h"
#include "nor.h"
#include "pad.h"
#include "platform.h"
#include "r_strip.h"
#include "things.h"

#include "doom_hw.h"

_Static_assert(DOOM_RAM == DOOM_RAM_SIZE, "DOOM_RAM");

uint8_t *doom_ram;
static uint16_t *px[2];
static uint8_t *cache, *block;

/* ---- storage: a small cache, because one flash command per short read is slow ---- */

#define LINE  256u
#define LINES (DOOM_CACHE / LINE)
static uint16_t tag[LINES];             /* line number + 1, 0 = empty */
volatile struct nor_stats nor_stats;

static void raw_read(uint32_t off, void *dst, uint32_t n)
{
    if (off > DOOM_DATA_ROOM || n > DOOM_DATA_ROOM - off || badge_read(off, dst, n))
        plat_panic("CANNOT READ THE GAME DATA");
}

void nor_read(uint32_t off, void *dst, uint32_t n)
{
    uint8_t *d = dst;
    if (n > 2 * LINE) {
        raw_read(off, d, n);
        return;
    }
    while (n) {
        uint32_t l = off / LINE, in = off % LINE, k = LINE - in, s = l % LINES;
        if (k > n)
            k = n;
        if (off >= DOOM_DATA_ROOM)
            plat_panic("BAD GAME DATA ADDRESS");
        if (tag[s] != l + 1u) {
            tag[s] = 0;
            raw_read(l * LINE, cache + s * LINE, LINE);
            tag[s] = (uint16_t)(l + 1u);
        }
        memcpy(d, cache + s * LINE + in, k);
        d += k;
        off += k;
        n -= k;
    }
}

int  nor_read_async(uint32_t off, void *dst, uint32_t n, int prio) { (void)prio; nor_read(off, dst, n); return 1; }
bool nor_done(int t) { (void)t; return true; }
void nor_wait(int t) { (void)t; }
void nor_wait_all(void) {}
int  nor_col_start(uint32_t off, void *dst, uint32_t n)
{
    if (!n || n > 256u)
        return -1;
    nor_read(off, dst, n);
    return 0;
}
void nor_col_wait(void) {}
int  nor_erase(uint32_t a, unsigned c) { (void)a; (void)c; return -1; }     /* the game never writes flash */
int  nor_program(uint32_t a, const void *s, uint32_t n) { (void)a; (void)s; (void)n; return -1; }
void nor_recover(void) {}

/* One file, at a fixed place: no file system. */
static uint32_t pack_size(void)
{
    uint8_t h[16];
    nor_read(0, h, sizeof(h));
    uint32_t n = h[12] | h[13] << 8 | h[14] << 16 | (uint32_t)h[15] << 24;
    return memcmp(h, "DMCD", 4) || n > DOOM_DATA_ROOM ? 0 : n;
}

int fat_mount(fat_vol_t *v, uint32_t base)
{
    if (base != DMC_VOL_MAIN || !pack_size())
        return FAT_E_BPB;
    memset(v, 0, sizeof(*v));
    v->nroot = 1;
    v->nclus = (uint16_t)((pack_size() + 4095u) >> 12);
    v->cshift = 12;
    return FAT_OK;
}

int fat_open(const fat_vol_t *v, const char *name, dmc_file_t *f)
{
    if (memcmp(name, "DOOM ", 5))
        return FAT_E_NOFILE;
    if (f->max < 1)
        return FAT_E_FRAG;
    f->data = v->data;
    f->size = pack_size();
    f->cshift = v->cshift;
    dmc_extents[f->first].lcl = 0;
    dmc_extents[f->first].pcl = 2;
    dmc_extents[f->first].n = v->nclus;
    f->next = 1;
    return FAT_OK;
}

int fat_dir(const fat_vol_t *v, const char *name, uint32_t *addr)
{
    (void)v;
    if (memcmp(name, "UI ", 3))
        return FAT_E_NOFILE;
    *addr = 0;
    return FAT_OK;
}

int fat_create(uint32_t base, const char *name, unsigned n, unsigned maxext, uint32_t erase, uint8_t *buf, dmc_file_t *f)
{
    (void)base; (void)name; (void)n; (void)maxext; (void)erase; (void)buf; (void)f;
    return FATW_E_FULL;                 /* no saved games */
}

int settings_load(void *d, uint32_t n, uint16_t v) { (void)d; (void)n; (void)v; return -1; }
int settings_save(const void *s, uint32_t n, uint16_t v) { (void)s; (void)n; (void)v; return -1; }

/* ---- screen ---- */

#define VIEW_TOP 8                      /* first engine row shown */
#define VIEW_X   40                     /* first engine column shown */
#define BAR_Y    192
#define BAR_X    40
#define MENU_Y   44

uint16_t pump_lut[256];
volatile struct pump_stats pump_stats;
static int px_cur, p_x, p_y0, p_y1, p_dbl;
enum { M_VIEW, M_MENU, M_PROMPT, M_FULL };
static uint8_t mode = M_FULL;           /* what the panel shows, changed between pictures only */

static uint16_t *next_buf(void)
{
    px_cur ^= 1;                        /* the other one may still be on its way to the panel */
    return px[px_cur];
}

static void fill(int x, int y, int w, int h, uint16_t c)
{
    while (h) {
        int n = DOOM_PX_BYTES / 2 / w;
        if (n > h)
            n = h;
        uint16_t *b = next_buf();
        for (int i = 0; i < w * n; i++)
            b[i] = c;
        badge_blit(x, y, w, n, b);
        y += n;
        h -= n;
    }
}

extern const uint8_t font8x8[95][8];

static void text(int y, const char *s, uint16_t fg)
{
    int n = (int)strlen(s);
    if (n > 28)
        n = 28;
    if (!n)
        return;
    uint16_t *b = next_buf();
    for (int i = 0; i < n; i++) {
        unsigned c = (unsigned char)s[i] - 32u;
        const uint8_t *g = font8x8[c < 95u ? c : '?' - 32];
        for (int r = 0; r < 8; r++)
            for (int k = 0; k < 8; k++)
                b[r * n * 8 + i * 8 + k] = g[r] & (0x80u >> k) ? fg : 0;
    }
    badge_blit(120 - n * 4, y, n * 8, 8, b);
}

void pump_begin(int x0, int x1, int y0, int y1, int flags)
{
    p_x = x0;
    (void)x1;
    p_y0 = y0;
    p_y1 = y1;
    p_dbl = flags & PUMP_DOUBLE;
}

/* n columns of the 3D view, h pixels each; engine column of the first is x */
static void view_cols(const uint8_t *cols, int n, int h, int x, int step, int first)
{
    uint16_t *b = next_buf();
    int w = n * step, rows = 0, top = p_y0 > first ? p_y0 : first;
    for (int y = top; y < first + DOOM_PX_ROWS && y < p_y0 + h; y++, rows++) {
        const uint8_t *s = cols + (y - p_y0);
        uint16_t *d = b + rows * w;
        for (int i = 0; i < n; i++, s += h) {
            uint16_t c = pump_lut[*s];
            *d++ = c;
            if (step == 2)
                *d++ = c;
        }
    }
    if (rows)
        badge_blit(x - VIEW_X, top - first, w, rows, b);
}

/* Average of four RGB565 pixels */
static uint16_t mix4(uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
#define SPREAD(v) (((uint32_t)(v) | (uint32_t)(v) << 16) & 0x07E0F81Fu)
    uint32_t s = ((SPREAD(a) + SPREAD(b) + SPREAD(c) + SPREAD(d)) >> 2) & 0x07E0F81Fu;
    return (uint16_t)(s | s >> 16);
}

static void bar_cols(const uint8_t *cols, int n, int h, int x)
{
    uint16_t *b = next_buf();
    int w = n / 2;
    for (int r = 0; r < h / 2; r++)
        for (int i = 0; i < w; i++) {
            const uint8_t *s = cols + 2 * i * h + 2 * r;
            b[r * w + i] = mix4(pump_lut[s[0]], pump_lut[s[1]], pump_lut[s[h]], pump_lut[s[h + 1]]);
        }
    badge_blit(BAR_X + x / 2, BAR_Y + (p_y0 - LCD_BAR_Y) / 2, w, h / 2, b);
}

/* Menus at full size, other full screens at 3/4 size. The engine sends a few columns at a time;
 * r_band.c makes every window whole blocks of 16 x 8, so collect 16 columns, then send them. */
static void menu_cols(const uint8_t *cols, int n, int h)
{
    while (n) {
        int at = p_x & 15, k = 16 - at;
        if (k > n)
            k = n;
        memcpy(block + at * h, cols, (size_t)(k * h));
        cols += k * h;
        n -= k;
        p_x += k;
        if (p_x & 15)
            continue;
        int x = p_x - 16;
        if (mode == M_FULL) {
            uint16_t *b = next_buf();
            int rows = h * 3 / 4;
            for (int y = 0; y < rows; y++)
                for (int i = 0; i < 12; i++)
                    b[y * 12 + i] = pump_lut[block[i * 4 / 3 * h + y * 4 / 3]];
            badge_blit(x * 3 / 4, MENU_Y + p_y0 * 3 / 4, 12, rows, b);
        } else {
            int off = mode == M_PROMPT ? 40 : 4, a = 0, e = 16;        /* columns left of the panel */
            while (a < e && x + a < off)
                a++;
            while (e > a && x + e > off + 240)
                e--;
            if (e > a)
                view_cols(block + a * h, e - a, h, x + a - off + VIEW_X, 1, -16);
        }
    }
}

void pump_submit(const uint8_t *cols, int ncols)
{
    int h = p_y1 - p_y0 + 1, step = p_dbl ? 2 : 1;
    pump_stats.fills += (uint32_t)ncols;
    if (p_y0 >= LCD_BAR_Y) {
        for (int i = 0; i < ncols; i += 64, p_x += 64)
            bar_cols(cols + i * h, ncols - i < 64 ? ncols - i : 64, h, p_x);
        p_x += ncols - ((ncols + 63) & ~63);
    } else if (p_y0 >= LCD_VIEW_H) {
        p_x += ncols;                   /* the message line has no place on the round panel */
    } else if (fe.flags & FE_VIEW) {
        int most = 16 / step;
        while (ncols > 0) {
            int n = ncols < most ? ncols : most, a = 0, e = n;
            while (a < e && p_x + a * step < VIEW_X)
                a++;
            while (e > a && p_x + e * step > VIEW_X + 240)
                e--;
            if (e > a)
                view_cols(cols + a * h, e - a, h, p_x + a * step, step, VIEW_TOP);
            cols += n * h;
            p_x += n * step;
            ncols -= n;
        }
    } else {
        menu_cols(cols, ncols, h);
    }
}

/* Everything is converted at once, so the engine's buffers are free when pump_submit returns. */
void pump_skip(int n) { p_x += n; }
void pump_sync(int max) { (void)max; }
int  pump_pending(void) { return 0; }
void pump_end(void) { badge_blit_wait(); }

/* The engine's own text screens belong to another device. */
void lcd_fill(int x0, int y0, int x1, int y1, uint16_t c) { (void)x0; (void)y0; (void)x1; (void)y1; (void)c; }
void lcd_begin(int x0, int y0, int x1, int y1) { (void)x0; (void)y0; (void)x1; (void)y1; }
void lcd_push(uint16_t c) { (void)c; }
void lcd_end(void) {}

/* ---- time, faults ---- */

static uint8_t slept;
void plat_init(void) {}
uint32_t plat_ms(void) { return badge_ms(); }
uint32_t plat_cycles(void) { return badge_us(); }
void plat_idle(void) { slept = 1; badge_sleep(); }
void plat_delay_ms(uint32_t ms)
{
    uint32_t t = badge_ms();
    do
        plat_idle();
    while (badge_ms() - t < ms);
}
uint32_t plat_buttons(void) { return 0; }        /* everything comes in through the pad */
int plat_event(void) { return -1; }
void plat_power_off(void) { badge_restart(); }
uint32_t plat_stack_used(void) { return 0; }
void plat_fault_get(struct plat_fault *f) { memset(f, 0, sizeof(*f)); }
void plat_fault_hook(void (*fn)(void)) { (void)fn; }
void plat_fault_line(const char *l, uint32_t v) { (void)l; (void)v; }

/* Shows the message until a button is pressed, then restarts the badge. */
void plat_panic(const char *msg)
{
    char l[25];
    int y = 96;
    badge_note(msg);
    fill(0, 0, 240, 240, 0);
    text(70, "DOOM STOPPED", 0xF800);
    while (*msg && y < 150) {
        int n = 0;
        while (msg[n] && n < 24)
            n++;
        if (msg[n])
            for (int k = n; k > 12; k--)
                if (msg[k] == ' ') {
                    n = k;
                    break;
                }
        memcpy(l, msg, (size_t)n);
        l[n] = 0;
        text(y, l, 0xFFFF);
        y += 12;
        msg += n;
        while (*msg == ' ')
            msg++;
    }
    text(170, "PRESS A BUTTON", 0x8410);
    badge_blit_wait();
    while (badge_key())
        badge_sleep();
    while (!badge_key() && !badge_must_stop())
        badge_sleep();
    badge_restart();
}

/* ---- controls ----
 * drag            walk and turn, measured from where the finger went down; in a menu: up and down
 * tap             open doors, press switches; in a menu: choose
 * tap at the edge below the view: next weapon
 * button 2        shoot (and open doors); in a menu: choose
 * button 1        menu; held for 2 seconds: leave the game
 */
#define TAP_MS   300u
#define TAP_MOVE 12
#define MENU_MOVE 20
#define FULL     48                     /* finger travel in pixels for full speed */

static uint8_t t_down, t_moved, k_old;
static int8_t flick;
static int t_x0, t_y0, t_x, t_y;
static uint32_t t_ms, k_ms;
static uint16_t pulse_bits;             /* buttons to press for a few tics, then release */
static uint8_t pulse_n;

static void pulse(unsigned bits)
{
    pulse_bits = (uint16_t)bits;
    pulse_n = 3;
}

static int16_t stick(int d)
{
    d = d * (PAD_DEAD + PAD_SPAN) / FULL;
    return (int16_t)(d > 660 ? 660 : d < -660 ? -660 : d);
}

/* Called by the engine before it builds each game step (35 a second). */
void gauge_tic(void)
{
    static uint32_t last;
    uint32_t now = badge_ms();
    if (now - last < 1000u / TICRATE)
        return;                         /* once per step, so that a pulse lasts */
    last = now;

    int16_t ax[PAD_NAXES] = {0};
    unsigned b = 0;
    int x, y, menu = menuactive || messageToPrint || gamestate != GS_LEVEL;
    int key = badge_key();

    if (badge_touch(&x, &y)) {
        if (!t_down) {
            t_down = 1;
            t_moved = 0;
            t_x0 = x;
            t_y0 = y;
            t_ms = now;
        }
        t_x = x;
        t_y = y;
        int dx = x - t_x0, dy = y - t_y0;
        if (dx > TAP_MOVE || dx < -TAP_MOVE || dy > TAP_MOVE || dy < -TAP_MOVE)
            t_moved = 1;
        if (menu) {                     /* one line for every MENU_MOVE pixels: a short flick each */
            if (!flick && (dy >= MENU_MOVE || dy <= -MENU_MOVE)) {
                flick = dy > 0 ? -3 : 3;
                t_y0 += dy > 0 ? MENU_MOVE : -MENU_MOVE;
            }
        } else if (t_moved || now - t_ms > TAP_MS) {
            ax[PAD_LY] = stick(-dy);
            ax[PAD_RX] = stick(dx);
        }
    } else if (t_down) {
        t_down = 0;
        if (!t_moved && now - t_ms <= TAP_MS)
            pulse(menu ? PAD_ENTER : t_y >= BAR_Y ? PAD_NEXTW : PAD_USE);
    }

    if (flick) {                        /* two steps held, one released */
        if (flick != 1 && flick != -1)
            ax[PAD_LY] = flick > 0 ? 660 : -660;
        flick += flick > 0 ? -1 : 1;
    }

    if (key == 2)
        b |= menu ? PAD_ENTER : PAD_FIRE | PAD_USE;
    if (key == 1 && k_old != 1)
        k_ms = now;
    if (key == 1 && now - k_ms > 2000u)
        badge_restart();
    if (key != 1 && k_old == 1)
        pulse(PAD_MENU);
    k_old = (uint8_t)key;

    if (pulse_n) {
        pulse_n--;
        b |= pulse_bits;
    }
    pad_set(ax, b);
}

/* Once per picture. */
void gauge_poll(void)
{
    static int hp = -1, am = -1;
    if (badge_must_stop())
        badge_restart();
    if (!slept)
        badge_sleep();                  /* always leave time for the rest of the firmware */
    slept = 0;

    int want = messageToPrint ? M_PROMPT : menuactive ? M_MENU : gamestate == GS_LEVEL ? M_VIEW : M_FULL;
    if (want != mode) {                 /* start clean and let the engine send everything again */
        int all = want == M_FULL || mode == M_FULL;
        mode = (uint8_t)want;
        fill(0, 0, 240, all ? 240 : DOOM_PX_ROWS, 0);
        R_PaletteChanged();
        if (all)
            hp = am = -1;
    }
    if (gamestate != GS_LEVEL)
        return;
    const player_t *p = &players[consoleplayer];
    ammotype_t t = weaponinfo[p->readyweapon].ammo;
    int a = t < NUMAMMO ? p->ammo[t] : 1000;
    if (p->health != hp || a != am) {
        char s[24];
        hp = p->health;
        am = a;
        plat_fmt(s, sizeof(s), am < 1000 ? "HP %d  AMMO %d" : "HP %d", hp, am);
        fill(56, 212, 128, 8, 0);
        text(212, s, hp > 30 ? 0xFFFF : 0xF800);
    }
}

/* ---- parts of the original device that do not exist here ---- */

void bank_splash(void)
{
    fill(0, 0, 240, 240, 0);
    text(108, "LOADING DOOM", 0xF800);
    text(124, "HOLD BUTTON 1 TO QUIT", 0x8410);
}
void ble_poll(void) {}
int  usbctl_down(void) { return 0; }
void dji_start(void) {}
void dji_stop(void) {}
void dji_tic(void) {}
int  M_CheckParm(char *s) { (void)s; return 0; }
int  M_CheckParmWithArgs(char *s, int n) { (void)s; (void)n; return 0; }
int    myargc;
char **myargv;

/* Demo passes and their statistics (dmc_demo.c) are not part of this port. */
const volatile dmc_test_t dmc_test;
int dmc_render = 1;
dmc_run_t dmc_run;
uint8_t *dmc_hash_top;
const char dmc_demo_names[RES_DEMOS][12] = {"", "", "", ""};
void dmc_run_demos(void) {}
int  dmc_demo_open(const char *name, uint32_t *size) { (void)name; *size = 0; return -1; }
void dmc_demo_read(uint32_t off, void *dst, uint32_t n) { (void)off; memset(dst, 0x80, n); }
void dmc_level_begin(void) { o_seq_page = NULL; o_seq_drop = NULL; }
void dmc_level_end(void) {}

void doom_run(void *ram, void *pixels, void *rest)
{
    doom_ram = ram;
    px[0] = pixels;
    px[1] = px[0] + DOOM_PX_BYTES / 2;
    cache = rest;
    block = cache + DOOM_CACHE;
    memset(tag, 0, sizeof(tag));
    app_main();
}
