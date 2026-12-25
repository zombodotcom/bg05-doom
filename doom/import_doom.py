"""Copy the Doom engine into a build tree and adapt it to the badge.
Usage: python import_doom.py <usbdoom>/src/doom <generated sources> <output dir>

symbols.txt lists the engine's own names; they get a dm_ prefix, so that none can clash with the firmware.

Engine: DMC100-Doom (GPL-2.0-or-later) in the form of atc1441's USB-stick port. Every edit must match."""
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SRC, GEN, OUT = (Path(a) for a in sys.argv[1:4])
SYMS, ONE, PORT = HERE / "symbols.txt", HERE / "onelevel.h", HERE.parent / "port"
if OUT.exists():
    shutil.rmtree(OUT)      # only ever this script's own output
OUT.mkdir(parents=True)

SKIP = {"am_map.c", "z_zone.c", "m_argv.c", "w_wad.c", "w_file.c", "dmc_hash.c", "dmc_usb.c", "dmc_report.c",
        "dmc_demo.c", "s_pcspk.c", "fat12.c", "fat_write.c", "settings.c", "rt.c", "gestures.c"}
C_DIRS = ["engine", "port/data", "port/render", "port/obj", "port/game"]
files = [p for d in C_DIRS for p in sorted((SRC / d).glob("*.c")) if p.name not in SKIP]
files += [SRC / "port/math/trig.c", SRC / "platform/apps/ui.c", SRC / "platform/py32/text.c",
          SRC / "platform/py32/font8x8.c", SRC / "platform/py32/ovl_resident.c"]
H_DIRS = ["engine", "engine/stub/include", "port/data", "port/render", "port/obj", "port/game", "port/math",
          "port/ovl", "platform", "platform/apps", "controller/rc-n1", "tests/lockstep"]
for d in H_DIRS:
    for p in (SRC / d).glob("*.h"):
        (OUT / d).mkdir(parents=True, exist_ok=True)
        shutil.copyfile(p, OUT / d / p.name)

EDITS = {
    "port/render/r_frame.c": [
        ("extern uint8_t __frame_start[], __frame_max[];\n", ""),
        # the round panel shows engine columns 40-279 only: do not draw strips that are cut off
        ("        int s1 = s0 + lay.w < viewwidth ? s0 + lay.w : viewwidth;\n",
         "        int s1 = s0 + lay.w < viewwidth ? s0 + lay.w : viewwidth;\n"
         "        if (!tempscreen && ((s1 << detailshift) <= 40 || (s0 << detailshift) >= 280)) {\n"
         "            pump_skip((s1 - s0) << detailshift);\n            continue;\n        }\n")],
    "port/obj/things.h": [("extern byte\t\t__ram_end[];\n", "")],
    "port/game/dmc_fw.h": [("extern uint8_t __frame_start[], __ram_end[], __core_size[], __dmc_variant[];\n", "")],
    # imitates a memory overrun of the 1993 program for old recordings; not wanted here
    "engine/p_maputl.c": [("    {4,   &%s,%sfalse}," % (n, " " * (29 - len(n))), "    {4,   NULL, false},")
                          for n in ("lowfloor", "openbottom", "opentop", "openrange")],
    # this one-level pack has no title pictures and no demos: start the level again instead
    "engine/d_main.c": [("    gameaction = ga_nothing;\n    demosequence = -1;\n    D_AdvanceDemo ();\n",
                         "    G_DeferedInitNew (gameskill, 1, 1);\n")],
    "engine/m_menu.c": [
        ("on the meter.\\n\\npress a key.", "on the badge.\\n\\ntap to go on."),
        # no save file, USB drive or benchmark on the badge
        ("    loadgame,\n    savegame,\n    quitdoom,\n", "    quitdoom,\n"),
        ("    {1,DMC_UI_M_LOADG,M_LoadGame},\n    {1,DMC_UI_M_SAVEG,M_SaveGame},\n", ""),
        ("    messages,\n    sound,\n    usbdrive,\n    benchmark,\n    opt_end\n", "    messages,\n    sound,\n    music,\n    opt_end\n"),
        ("    {1,DMC_UI_M_MESSG,	M_ChangeMessages},\n    {2,-1,		M_ChangeSound},\n    {1,-1,		M_UsbDrive},\n"
         "    {1,-1,		M_Benchmark}\n", "    {1,DMC_UI_M_MESSG,	M_ChangeMessages},\n    {2,-1,		M_ChangeSound},\n    {2,-1,		M_ChangeMusic}\n"),
        ('    M_OptionText(usbdrive, "usb drive", NULL);\n'
         '    M_OptionText(benchmark, "benchmark", NULL);\n',
         '    M_OptionText(music, "music", soundNames[dmc_set.pad[0] % 3]);\n'),
        # music is new: this DOOM had none. Its setting lives in a spare byte
        ("static void M_ChangeSound(int choice);\n", "static void M_ChangeSound(int choice);\nstatic void M_ChangeMusic(int choice);\n"),
        ("static void M_ChangeSound(int choice)\n{\n",
         "static void M_ChangeMusic(int choice)\n{\n    dmc_set.pad[0] = (dmc_set.pad[0] + (choice ? 1 : 2)) % 3;\n"
         "    snd_music(dmc_set.pad[0]);\n    fe.flags |= FE_SETTINGS;\n}\n\nstatic void M_ChangeSound(int choice)\n{\n"),
        # there is no keyboard to press y on
        ("static void M_Text(mtext_t *t, const char *s, int id)\n{\n",
         "static void M_Text(mtext_t *t, const char *s, int id)\n{\n"
         "    if (!s && id == DMC_STR_DOSY)\n\ts = \"tap: yes   button 1: no\";\n"
         "    if (!s && id == DMC_STR_ENDGAME)\n\ts = \"start the level again?\\n\\ntap: yes   button 1: no\";\n"
         "    if (!s && id == DMC_STR_NIGHTMARE)\n\ts = \"are you sure? this skill level\\nisn't even remotely fair.\\n\\ntap: yes   button 1: no\";\n")],
    "engine/p_local.h": [("extern ticscratch_t\tdmc_tic;", "#define dmc_tic (*(ticscratch_t *)(void *)(doom_ram + 6912))")],
    "platform/platform.h": [("extern uint8_t __frame_min[], __frame_max[];\n", "")],
    "platform/lcd.h": [("void pump_sync(int max);", "void pump_skip(int px);  // columns that are not drawn\nvoid pump_sync(int max);")],
    # the status bar is halved, so its changed parts must start and end on whole pairs
    "port/render/r_band.c": [("    for (int x = x0; x <= x1; x++)\n        bar_dirty", "    x0 &= ~3;\n    x1 |= 3;\n    for (int x = x0; x <= x1; x++)\n        bar_dirty"),
        # menus are shown at 3/4 size: whole blocks of 16 x 8 become 12 x 6
        ("    R_PumpWindow(x0, x1, lcdy, lcdy + h - 1, 0);\n",
         "    if (!(fe.flags & FE_VIEW) && lcdy < LCD_HUD_Y) {\n"
         "        int up = lcdy & 7;\n        x0 &= ~15;\n        x1 |= 15;\n"
         "        lcdy -= up;\n        y0 -= up;\n        h = (h + up + 7) & ~7;\n    }\n"
         "    R_PumpWindow(x0, x1, lcdy, lcdy + h - 1, 0);\n"),
        ("        int b = a + bytes / h - 1;\n", "        int b = a + (bytes / h & ~3) - 1;\n")],
    # no installer and no USB drive here: say what is wrong and stop
    "port/game/fe_play.c": [("    snd_volume(dmc_set.sound);\n", "    snd_volume(dmc_set.sound);\n    snd_music(dmc_set.pad[0]);\n")],
    "port/game/dmc_boot.c": [
        ("    dmc_set.sound = SND_LOW;\n", "    dmc_set.sound = SND_LOW;\n    dmc_set.pad[0] = SND_LOW;      // music\n"),
        ("        return installer();\n", '        plat_panic("NO GAME DATA. SEND IT FROM THE PC.");\n'),
        ("        return data_error(e, upd, r);\n", '        plat_panic("GAME DATA IS DAMAGED. SEND IT AGAIN FROM THE PC.");\n')],
}
for f in sorted(OUT.rglob("*.h")):
    rel = f.relative_to(OUT).as_posix()
    s = f.read_text(encoding="utf-8", errors="surrogateescape")
    n = re.sub(r"(?m)^extern (uint8_t|byte)\s+__(dyn_free|frame_start|ram_end|frame_min|frame_max)\[\];.*\n", "", s) \
        if rel in ("platform/platform.h",) else s
    for old, new in EDITS.pop(rel, []):
        assert n.count(old) == 1, (rel, n.count(old), old)
        n = n.replace(old, new)
    if n != s:
        f.write_text(n, encoding="utf-8", errors="surrogateescape", newline="\n")

sources = []
for p in files + [GEN / n for n in ("info.c", "colormap.c", "trig_tables.c", "view.c")]:
    rel = "gen/" + p.name if p.parent == GEN else p.relative_to(SRC).as_posix()
    s = p.read_text(encoding="utf-8", errors="surrogateescape")
    for old, new in EDITS.pop(rel, []):
        assert s.count(old) == 1, (rel, s.count(old), old)
        s = s.replace(old, new)
    head = ("#define DOOM_REAL_POST\n" if p.name == "d_event.c" else "") + '#include "doom_port.h"\n#include "onelevel.h"\n#line 1\n'
    (OUT / rel).parent.mkdir(parents=True, exist_ok=True)
    (OUT / rel).write_text(head + s, encoding="utf-8", errors="surrogateescape", newline="\n")
    sources.append(rel)
assert not EDITS, EDITS.keys()
for p in GEN.glob("*.h"):
    shutil.copyfile(p, OUT / "gen" / p.name)

LIBC = {"memcpy", "memmove", "memset", "memcmp", "strlen", "app_main"}
names = [n for n in SYMS.read_text().split() if re.fullmatch(r"[A-Za-z]\w*", n) and n not in LIBC]
names += ["app_main"] + re.findall(r"(?m)^(?:const |volatile |extern |static )*[\w ]+?[ *](\w+)\(", "")
extra = """gauge_tic gauge_poll ble_poll bank_splash fat_mount fat_open fat_dir fat_create settings_load settings_save
nor_read nor_read_async nor_done nor_wait nor_wait_all nor_col_start nor_col_wait nor_erase nor_program nor_recover nor_stats
pump_lut pump_stats pump_begin pump_submit pump_sync pump_skip pump_pending pump_end lcd_fill lcd_text lcd_begin lcd_push lcd_end
plat_init plat_ms plat_cycles plat_idle plat_delay_ms plat_power_off plat_stack_used plat_fault_get plat_fault_hook
plat_fault_line plat_panic plat_buttons plat_event usbctl_down dji_start dji_stop dji_tic snd_volume snd_play snd_stop snd_busy
M_CheckParm M_CheckParmWithArgs myargc myargv dmc_test dmc_render dmc_run dmc_hash_top dmc_demo_names dmc_run_demos
dmc_demo_open dmc_demo_read dmc_level_begin dmc_level_end""".split()
names = sorted(set(names) | set(extra))
(OUT / "doom_names.h").write_text("#pragma once\n" + "".join(f"#define {n} dm_{n}\n" for n in names), newline="\n")
shutil.copyfile(ONE, OUT / "onelevel.h")
for n in ("doom_port.h", "doom_hw.h", "doom_sound.h", "doom_music.h", "doom_music_tab.h", "doom_badge.c", "doom_sound.c",
          "doom_music.c", "doom_opl.c"):
    s = (PORT / n).read_text(encoding="utf-8")
    (OUT / n).write_text(('#include "doom_port.h"\n#include "onelevel.h"\n#line 1\n' if n.endswith(".c") else "") + s, encoding="utf-8", newline="\n")
sources += ["doom_badge.c", "doom_sound.c", "doom_music.c", "doom_opl.c"]
(OUT / "sources.txt").write_text("\n".join(sources) + "\n", newline="\n")
print(len(sources), "Doom sources,", len(names), "names prefixed")
