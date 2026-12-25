"""Leave only DOOM and Settings in the badge menu. Usage: python trim_menu.py <sdk>/SDK

Removes Bluetooth spoofing, the scanner and the mouse, and the debug text nobody can read, which makes room for
the game. Run once, after badge-menu.patch is applied. Nothing is written unless every edit matches."""
import re
import sys
from pathlib import Path

S = Path(sys.argv[1])
UI, PROF = "apps/common/ui/lvgl_v8/", "apps/common/third_party_profile/"
out = {}


class Src:
    def __init__(self, rel):
        self.p = S / rel
        self.s = self.p.read_text(encoding="utf-8", errors="surrogateescape")
        out[self.p] = self

    def sub(self, old, new, n=1):
        assert self.s.count(old) == n, (self.p.name, self.s.count(old), old[:90])
        self.s = self.s.replace(old, new)

    def cut(self, start, end, new=""):
        """Replace from `start` up to (not including) the next `end`."""
        assert self.s.count(start) == 1, (self.p.name, self.s.count(start), start[:90])
        a = self.s.index(start)
        b = self.s.index(end, a + len(start))
        self.s = self.s[:a] + new + self.s[b:]


# ---- the menu
m = Src(UI + "lvgl_main.c")
m.cut("/* ---- Bluetooth Scanner screen and logic ---- */", "/* ---- Charge screen + BLE battery gate")
m.cut("/* Deferred scan handling: the HCI hook", "/* The badge boots with BLE off;")
m.cut("/* ---- Mouse tool: the touchscreen as a BLE trackpad", "static void settings_back_cb(lv_event_t *e)")
m.cut("static void get_ble_name_from_adv(", "static void badge_menu_build(void)\n{\n", '#include "bg05_doom.h"\n\n')
m.cut("/* Spoof/clone mode: while active, the peripheral advertises", "u8 g_rcsp_own_ble_addr[6];")
m.sub("(saved at BLE start, restored after spoof)", "(saved at BLE start)")
m.cut('/* 1 when the device list was opened from the "Spoofing Bluetooth" menu', "/* Set by the BLE OTA path",
      "static void bg05_close(void);      /* bg05_doom.h */\n")
m.sub("(Scanner / Spoof / Mouse / Update)", "(Scanner / Mouse / Update)")
m.sub("(Scanned/Scanner/Spoof, Mouse, Update)", "(Scanner, Mouse, Update)")
m.cut("    if (g_scanner_active) { ble_op_scan_enable(0); }\n", "    g_badge_mouse_mode = 0;\n", "    bg05_close();\n")
m.cut("    /* Mouse screen: the whole screen is the trackpad.", '    /* Settings screen: "Update"')
m.cut("    /* Scanner screen: scrollable device list and a back button. */", "    /* Lock / screensaver screen: a full-screen wallpaper.")
m.sub("static lv_obj_t *g_menu_btns[4];", "#define MENU_ITEMS 2\nstatic lv_obj_t *g_menu_btns[MENU_ITEMS];")
loop = "    for (int i = 0; i < 4; i++) {\n        if (g_menu_btns[i]) { lv_group_add_obj(g_kp_group, g_menu_btns[i]); }"
m.sub(loop, loop.replace("i < 4", "i < MENU_ITEMS"), 2)
m.sub("""    static const char *const items[4] = {
        "Bluetooth Spoofing", "Bluetooth Mouse", "Bluetooth Scanner", "Settings"
    };
""", """    static const char *const items[MENU_ITEMS] = {
        "DOOM", "Settings"
    };
    static const lv_event_cb_t opens[MENU_ITEMS] = {
        bg05_doom_cb, settings_open_cb
    };
    bg05_build();
""")
m.sub("    for (int i = 0; i < 4; i++) {\n        lv_obj_t *btn = g_menu_btns[i] = lv_btn_create(scr);",
      "    for (int i = 0; i < MENU_ITEMS; i++) {\n        lv_obj_t *btn = g_menu_btns[i] = lv_btn_create(scr);")
m.sub("        /* Keep the complete four-button menu inside the round 240px panel. */\n        lv_obj_set_size(btn, 164, 34);\n"
      "        lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, 45 + i * 38);\n",
      "        lv_obj_set_size(btn, 170, 54);\n        lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, 62 + i * 66);\n")
m.cut("        /* item 1 = Mouse (trackpad), item 2 = Scanner", "        lv_obj_t *lbl = lv_label_create(btn);",
      "        lv_obj_add_event_cb(btn, opens[i], LV_EVENT_SHORT_CLICKED, (void *)items[i]);\n")
m.sub("                            if (lv_scr_act() == g_mouse_scr) { mouse_back_cb(NULL); }\n",
      "                            bg05_close();\n")
m.sub("                            if (lv_scr_act() == g_scanner_detail_scr) { scanner_detail_back_cb(NULL); }\n", "")
m.sub("                            if (lv_scr_act() == g_scanner_scr) { scanner_back_cb(NULL); }\n", "")
m.cut("            /* Live-refresh the device detail scene as GATT discovery", "            lv_timer_handler();\n            os_time_dly(1);   /* ~10 ms */\n",
      "            bg05_tick();\n")
m.s = re.sub(r"(?m)^static lv_obj_t \*g_mouse_(scr|keytgt);.*\n", "", m.s)
m.sub("     * Classic is closed only inside mouse_open_cb, synced with ble_on() (proven path). */", "     * Nothing here ever turns classic on. */")
left = [l for l in m.s.splitlines() if re.search(r"scanner_|g_mouse_|mouse_(open|back|pad)_cb|spoof", l, re.I)]
assert not left, left[:8]

# ---- the buttons
i = Src(UI + "porting/lv_port_indev.c")
i.s, k = re.subn(r"[ \t]*extern volatile unsigned char g_scanner_detail_active;\n[ \t]*extern volatile unsigned char g_scanner_retry_req;\n"
                 r"[ \t]*if \(g_scanner_detail_active\) \{\n[ \t]*g_scanner_retry_req = 1;\n([ \t]*)\} else if", r"\1if", i.s)
assert k == 1, k
i.cut("        /* On the GATT detail scene Button 2 = retry", "    }\n    if (lvkey) {",
      "        lvkey = LV_KEY_NEXT;    /* Button 2 = navigate */\n")

# ---- Bluetooth: always the badge's own address and name, no scanning
t = Src("apps/watch/mode/bt/bt.c")
t.cut("#ifdef CONFIG_BADGE_MENU\n/* ---- Badge Scanner: classic", "#if TCFG_BT_SUPPORT_MAP\n#define    PROFILE_CMD")
b = Src(PROF + "jieli/rcsp/ble_rcsp_server.c")
b.s = re.sub(r"so the spoof/clone mode can restore it", "so advertising can always use it", b.s)
b.cut("#ifdef CONFIG_BADGE_MENU\n    /* Badge BLE scanner: inspect every event", "    switch (packet_type) {")
a = Src(PROF + "jieli/rcsp/adv/ble_rcsp_adv.c")
a.cut("    /* Advertising address: the badge's advertising MAC is set by", "    /* Mouse mode: advertises a *conformant* BLE HID mouse",
      """    /* Always advertise from the badge's own address. */
    extern int app_ble_set_mac_addr(void *_hdl, void *addr);
    extern u8 g_rcsp_own_ble_addr[6];
    app_ble_set_mac_addr(rcsp_server_ble_hdl, g_rcsp_own_ble_addr);
    app_ble_set_mac_addr(rcsp_server_ble_hdl1, g_rcsp_own_ble_addr);
""")
a.cut("    /* Spoof/clone mode: emits an empty scan response", "    /* Advertises as \"EC-MOUSE\" while the Mouse screen is open")
a.sub("    if (g_badge_mouse_mode) {", "    if (0) {   /* the mouse was removed */", 2)
for x in (a, b):
    assert not re.search("spoof", x.s, re.I), x.p.name

# ---- debug text
c = Src("apps/watch/board/br35/sdk_config.h")
c.sub("#define TCFG_DEBUG_UART_ENABLE 1 ", "#define TCFG_DEBUG_UART_ENABLE 0 ")
# The sound library pins every effect into the image; nothing plays through it, so let unused ones go.
l = Src("interface/media/framework/section_text.ld")
l.s, k = re.subn(r"KEEP\((\*\(\.[a-z_]+\))\)", r"\1", l.s)
assert k == 5, k

for p, x in out.items():
    p.write_text(x.s, encoding="utf-8", errors="surrogateescape", newline="\n")
print("menu is now DOOM + Settings;", len(out), "files changed")
