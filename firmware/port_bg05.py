"""Retarget the BG02 badge firmware of ElectronicCats/jieli-ble-badge-research (commit 45c0e96) at the BG05.
Usage: python port_bg05.py <clone>      (on a clean checkout, before badge-menu.patch is applied)

The BG05's stock firmware V35924 lays out its 2 MiB flash differently from the BG02's V35922, and the update
image must state the layout of the badge it is meant for. Nothing is written unless every edit matches."""
import re
import sys
from pathlib import Path

R = Path(sys.argv[1])
out = {}


def edit(rel, *pairs):
    p = R / rel
    s = out.get(p) or p.read_bytes().decode("utf-8")
    for old, new in pairs:
        assert s.count(old) == 1, (rel, s.count(old), old[:90])
        s = s.replace(old, new)
    out[p] = s


# ---- the layout
edit("patches/badge/badge-menu.patch",
     ("+#define TCFG_SDFILE_FLASH_DEV_PATY_BASE       0x104000", "+#define TCFG_SDFILE_FLASH_DEV_PATY_BASE       0x103000"),
     ("+#define TCFG_SDFILE_FLASH_DEV_PATY_SIZE       0x089000", "+#define TCFG_SDFILE_FLASH_DEV_PATY_SIZE       0x08E000"),
     # the settings store; apply_doom.py moves it again, behind the game data
     ("+#define TCFG_DATA_FLASH_DEV_PATY_BASE          0x1A4000", "+#define TCFG_DATA_FLASH_DEV_PATY_BASE          0x1B0000"),
     ("+#define TCFG_VM_SIZE 44 // 44 KiB factory VM partition", "+#define TCFG_VM_SIZE 40 // 40 KiB factory VM partition"),
     ("+VM_LEN = 0xB000;", "+VM_LEN = 0xA000;"),
     ("+MODE_ADR = 0x104000;", "+MODE_ADR = 0x103000;"),
     ("+MODE_LEN = 0x89000;", "+MODE_LEN = 0x8E000;"))
edit("scripts/check_dg01_geometry.py",
     ('"VM":   (0x0F9000, 0x00B000)', '"VM":   (0x0F9000, 0x00A000)'),
     ('"MODE": (0x104000, 0x089000)', '"MODE": (0x103000, 0x08E000)'),
     ('"RESFS": (0x18D000, 0x06E000)', '"RESFS": (0x191000, 0x06A000)'))

# ---- the offline checks
edit("scripts/inspect_bg02_ota.py",
     ("FDB_START = 0x1A4000", "FDB_START = 0x1CB000"),
     ("FDB_END = 0x1B4000", "FDB_END = 0x1DB000"),
     ('b"V35922\\0" not in app', 'b"V35924\\0" not in app'),
     ("expected a verified V35922 factory application", "expected a verified V35924 factory application"),
     ("        check_reference(args.stock.read_bytes())\n",
      '        if str(args.stock) != "-":       # "-": no dump, check the package only\n'
      "            check_reference(args.stock.read_bytes())\n"))
p = R / "scripts/inspect_bg02_ota.py"
out[p], n = re.subn(r"ROUTINES = \(\n.*?\n\)\n", "ROUTINES = ()   # these are of V35922\n", out[p], flags=re.S)
assert n == 1

# ---- build without a dump of the badge: the only thing taken from it is a 64-byte partition entry, and that
#      can be computed (the idea is from DonutCatDev's bg02-ota-metadata branch)
edit("scripts/fix_area_table.py",
     ('type=Path, default=ROOT / "firmware" / "oem_DG01.bin")', "type=Path)"),
     ("def main() -> int:\n", '''def _bg05_directory() -> bytes:
    """EXT_RESERVED with RESFS in it, as in V35924. The same 64 bytes as in a real dump."""
    def entry(name, dcrc, eoff, esize, fl, rsv, idx):
        body = struct.pack("<HIIBBH", dcrc, eoff, esize, fl, rsv, idx) + (name + b"\\0").ljust(16, b"\\xff")
        return struct.pack("<H", jl_crc16(body)) + body
    child = entry(b"RESFS", 0xFFFF, 0x191000, 0x6A000, 0x92, 0x81, 1)
    return entry(b"EXT_RESERVED", jl_crc16(child), 32, 64, 0x93, 0xFF, 0) + child


def main() -> int:
'''))
p = R / "scripts/fix_area_table.py"
s = out[p]
a, b = s.index("    oem, oem_app_dir = _descrambled(a.oem, key)\n"), s.index("    # ---- 2. locate flash.bin")
out[p] = s[:a] + "    if a.oem is None:\n        block = _bg05_directory()\n    else:\n" + \
    "".join("    " + l if l.strip() else l for l in s[a:b].rstrip("\n").splitlines(True)) + "\n\n" + s[b:]

# ---- the build script: compiler outside of /opt, optional dump, and the files that our own edits change
MINE = """SDK/Makefile */lvgl_main.c */lock_wallpaper.h */ble_rcsp_adv.c */ble_rcsp_server.c */lv_port_indev.c */mode/bt/bt.c
*/sdk_config.h */section_text.ld */qix_raw_flash.c */lv_mem.c */lv_port_disp.c */board_ac707n_demo_cfg.h */build/Makefile.mk
*/sdk_used_list.c */audio_setup.c *_player.c */esco_recoder.c""".split()
edit("scripts/build-badge-fw.sh",
     ("[[ -x /opt/jieli/pi32v2/bin/clang ]]", "[[ -x ${JL_TC:-/opt/jieli/pi32v2}/bin/clang ]]"),
     ('export PATH="/opt/jieli/pi32v2/bin:${PATH}"', 'export PATH="${JL_TC:-/opt/jieli/pi32v2}/bin:${PATH}"'),
     ('apply --reverse --check "${REPO_ROOT}', "apply --reverse --check " + " ".join(f'--exclude="{f}"' for f in MINE) + ' "${REPO_ROOT}'),
     ('    [[ -n "${STOCK_DUMP}" && -f "${STOCK_DUMP}" ]] \\\n        || fail "BG02 OTA packaging requires --stock-dump PATH to your own 2 MiB backup"\n'
      "    python3 ", '    [[ -z "${STOCK_DUMP}" || -f "${STOCK_DUMP}" ]] || fail "no such file: ${STOCK_DUMP}"\n'
      '    [[ -z "${STOCK_DUMP}" ]] || python3 '),
     ('inspect_bg02_ota.py" "$STOCK_DUMP"', 'inspect_bg02_ota.py" "${STOCK_DUMP:--}"'))

for p, s in out.items():
    p.write_bytes(s.encode("utf-8"))
print("retargeted at the BG05,", len(out), "files changed")
