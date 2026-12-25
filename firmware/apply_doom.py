"""Add DOOM to the badge firmware. Usage: python apply_doom.py <sdk>/SDK <imported engine>
Run after trim_menu.py; the engine directory comes from import_doom.py. Can be run again after changes there."""
import re
import shutil
import sys
from pathlib import Path

PORT, S, ENG = Path(__file__).resolve().parent.parent / "port", Path(sys.argv[1]), Path(sys.argv[2])
NAMES = (ENG / "sources.txt").read_text().split()
out = {}


def put(p, s):
    out[p] = s


def once(s, old, new, where):
    assert s.count(old) == 1, (where, s.count(old), old[:90])
    return s.replace(old, new)


# ---- build rules
p = S / "build/Makefile.mk"
s = p.read_text(encoding="utf-8", errors="surrogateescape")
if "apps/doom_sdk" not in s:
    files = ["apps/doom_sdk/doom_sdk.c"] + ["apps/doom/" + n for n in NAMES]
    s = once(s, "\tapps/common/ui/lvgl_v8/lvgl_main.c \\\n",
             "\tapps/common/ui/lvgl_v8/lvgl_main.c \\\n" + "".join(f"\t{f} \\\n" for f in files), "sources")
    dirs = [".", "engine", "engine/stub/include", "port/data", "port/render", "port/obj", "port/game", "port/math",
            "port/ovl", "platform", "platform/apps", "controller/rc-n1", "tests/lockstep", "gen"]
    s = once(s, "$(BUILD_DIR)/%.c.o : %.c\n",
             "DOOM_FLAGS := -O2 -ffreestanding -fwrapv -fsigned-char -std=gnu11 -w -DDMC_FW -DDMC_HASHORDER -DDMC_SINE_L1 \\\n"
             "\t-DOVL_RESIDENT -DRC_SETS=256 -DMS_AUTOSTART_EP=1 -DMS_AUTOSTART_MAP=1 -DMS_AUTOSTART_SKILL=2 -DMS_BLOCKS=10 \\\n"
             "\t" + " ".join("-Iapps/doom/" + d for d in dirs) + "\n"
             "$(BUILD_DIR)/apps/doom/%.c.o : apps/doom/%.c\n"
             "\t$(info +CC $<)\n\t$(QUITE) $(MKDIR) $(@D)\n"
             "\t$(QUITE) $(CC) $(CFLAGS) $(DOOM_FLAGS) -MMD -MF $(@:.o=.d) -c $< -o $@\n\n"
             "$(BUILD_DIR)/%.c.o : %.c\n", "rule")
    put(p, s)
else:       # an earlier run added the engine: bring its file list up to date
    old = re.findall(r"\tapps/doom/\S+ \\\n", s)
    new = [f"\tapps/doom/{n} \\\n" for n in NAMES]
    if old != new:
        put(p, once(s, "".join(old), "".join(new), "file list"))

# ---- the firmware's settings store sat in the middle of the area the game data needs
p = S / "apps/watch/board/br35/board_ac707n_demo/board_ac707n_demo_cfg.h"
s = p.read_text(encoding="utf-8", errors="surrogateescape")
if "0x1CB000" not in s:
    put(p, once(s, "#define TCFG_DATA_FLASH_DEV_PATY_BASE          0x1B0000",
                "#define TCFG_DATA_FLASH_DEV_PATY_BASE          0x1CB000    /* behind the DOOM data (doom_hw.h) */", "FDB"))

# ---- game data over Bluetooth: open the flash commands for exactly that area, on the Update screen only
p = S / "apps/common/third_party_profile/jieli/rcsp/qix_raw_flash.c"
s = p.read_text(encoding="utf-8", errors="surrogateescape")
if "raw_allowed" not in s:
    s = once(s, "/* Preserve factory flash until a writable range is validated. */\n#define RAW_CODE_PROTECT_END      0\n"
                "#define RAW_CONFIG_PROTECT_START  0\n",
             "/* The DOOM data area (doom_hw.h): stock leftovers that this firmware never reads. The app, its\n"
             " * settings, the update loader's window (0x1DD000) and the per-device sectors are outside. */\n"
             "#define RAW_CODE_PROTECT_END      0x103000\n#define RAW_CONFIG_PROTECT_START  0x1CB000\n", "window")
    a = s.index("#ifdef CONFIG_BADGE_BOARD_BG02\n    if (cmd == QIX_CMD_RAW_ERASE || cmd == QIX_CMD_RAW_WRITE) {")
    b = s.index("#endif\n", a)
    s = s[:a] + """#ifdef CONFIG_BADGE_BOARD_BG02
    if ((cmd == QIX_CMD_RAW_ERASE || cmd == QIX_CMD_RAW_WRITE) && !raw_allowed()) {
        u8 response[5] = {2, 0, 0, 0, 0};
        raw_send(cmd == QIX_CMD_RAW_ERASE ? QIX_CMD_RAW_RET_ERASE : QIX_CMD_RAW_RET_WRITE,
                 response, sizeof(response));
        return 1;
    }
    if (cmd == QIX_CMD_RAW_APPLY) {
        u8 status = 2;
        raw_send(QIX_CMD_RAW_RET_APPLY, &status, 1);
        return 1;
    }
    if (cmd == QIX_CMD_RAW_CRC) {       /* [addr LE32][len LE32, up to 64 KB] -> [st][crc32 LE32], data area only */
        u8 r[5] = {2, 0, 0, 0, 0};
        if (plen >= 8) {
            u32 addr = p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
            u32 len  = p[4] | (p[5] << 8) | (p[6] << 16) | ((u32)p[7] << 24);
            if (addr >= RAW_CODE_PROTECT_END && addr < RAW_CONFIG_PROTECT_START && len <= 0x10000 &&
                len <= RAW_CONFIG_PROTECT_START - addr) {
                u32 crc = 0xFFFFFFFF;
                u8 buf[64];
                r[0] = 0;
                while (len) {
                    u32 n = len < sizeof(buf) ? len : sizeof(buf);
                    if (tzflash_read(buf, n, addr) < 0) { r[0] = 1; break; }
                    for (u32 i = 0; i < n; i++) {
                        crc ^= buf[i];
                        for (int k = 0; k < 8; k++) { crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1))); }
                    }
                    addr += n;
                    len -= n;
                }
                crc = ~crc;
                r[1] = crc; r[2] = crc >> 8; r[3] = crc >> 16; r[4] = crc >> 24;
            }
        }
        raw_send(QIX_CMD_RAW_RET_CRC, r, sizeof(r));
        return 1;
    }
""" + s[b:]
    s = once(s, "/* Try to handle a raw-flash command.", """#ifdef CONFIG_BADGE_BOARD_BG02
#define QIX_CMD_RAW_CRC           0xD5
#define QIX_CMD_RAW_RET_CRC       0xDD
/* Writing needs the Update screen, like a firmware update, and never runs next to one: the flag is 1 for a
 * firmware update and 2 for this. It is cleared when the PC disconnects. */
static u8 raw_allowed(void)
{
    extern u8 bg02_update_try_begin(void);
    extern volatile u8 g_badge_update_active;
    if (bg02_update_try_begin()) { g_badge_update_active = 2; }
    return g_badge_update_active == 2;
}
#endif

/* Try to handle a raw-flash command.""", "allowed")
    s = once(s, "    if (cmd == QIX_CMD_RAW_ERASE || cmd == QIX_CMD_RAW_WRITE || cmd == QIX_CMD_RAW_APPLY) {\n",
             "#ifndef CONFIG_BADGE_BOARD_BG02    /* raw_allowed() has done it */\n"
             "    if (cmd == QIX_CMD_RAW_ERASE || cmd == QIX_CMD_RAW_WRITE || cmd == QIX_CMD_RAW_APPLY) {\n", "flag")
    s = once(s, "        g_badge_update_active = 1;\n    }\n", "        g_badge_update_active = 1;\n    }\n#endif\n", "flag end")
    put(p, s)

# ---- let DOOM take over the menu's memory
p = S / "apps/common/ui/lvgl_v8/src/misc/lv_mem.c"
s = p.read_text(encoding="utf-8", errors="surrogateescape")
if "bg05_lv_pool" not in s:
    old = "static LV_ATTRIBUTE_LARGE_RAM_ARRAY MEM_UNIT work_mem_int[LV_MEM_SIZE / sizeof(MEM_UNIT)];\n"
    put(p, once(s, old, old.replace("];", "] __attribute__((aligned(16)));") +
                "void *bg05_lv_pool(uint32_t *size) { *size = sizeof(work_mem_int); return work_mem_int; }   /* DOOM */\n", "pool"))
p = S / "apps/common/ui/lvgl_v8/porting/lv_port_disp.c"
s = p.read_text(encoding="utf-8", errors="surrogateescape")
if "bg05_lv_pixels" not in s:
    m = re.search(r"    static lv_color_t buf_2\[TCFG_LCD_FB_CNT\]\[LCD_WIDTH \* TCFG_LCD_FB_LINES\][^\n]*\n", s)
    s = s.replace(m[0], "")
    put(p, once(s, "void lv_port_disp_init(void *param)\n",
                m[0][4:] + "void *bg05_lv_pixels(uint32_t *size) { *size = sizeof(buf_2); return buf_2; }   /* DOOM */\n\n"
                "void lv_port_disp_init(void *param)\n", "pixels"))

for p, s in out.items():
    p.write_text(s, encoding="utf-8", errors="surrogateescape", newline="\n")


def same(a, b):
    return b.exists() and a.read_bytes() == b.read_bytes()


# this script's own files from an earlier run that the engine no longer has; the linker takes every object it finds
for f in list((S / "apps/doom").rglob("*.c")):
    rel = f.relative_to(S / "apps/doom")
    if rel.as_posix() not in NAMES:
        f.unlink()
        for ext in (".o", ".d"):
            (S / "objs/apps/doom" / (rel.as_posix() + ext)).unlink(missing_ok=True)

# copy only what changed, so that the next build stays short
for f in ENG.rglob("*"):
    if f.is_file() and not f.name.startswith("host"):
        t = S / "apps/doom" / f.relative_to(ENG)
        if not same(f, t):
            t.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(f, t)
for a, b in ((PORT / "doom_sdk.c", S / "apps/doom_sdk/doom_sdk.c"), (PORT / "doom_hw.h", S / "apps/doom_sdk/doom_hw.h"),
             (PORT / "bg05_doom.h", S / "apps/common/ui/lvgl_v8/bg05_doom.h")):
    if not same(a, b):
        b.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(a, b)
print("DOOM is in the build;", len(out), "firmware files edited")
