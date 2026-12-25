"""Add the badge's one-level pack to the DMC100-Doom converter. Usage: python add_pack.py <dmc100>/tools/conv/pack.py"""
import sys
from pathlib import Path

p = Path(sys.argv[1])
s = p.read_text(encoding="utf-8")
if '"BADGE"' not in s:
    old = '    "E1M1": {"maps": ["E1M1"], "base": 0,'
    assert s.count(old) == 1
    p.write_text(s.replace(old, '    "BADGE": {"maps": ["E1M1"], "base": 0, "mips": 3, "greedy": False, "xshift": 0,\n'
                                '             "ui_exclude": ("HELP1", "HELP2", "CREDIT"), "ui_half": (), "demo": False, "doomx": False},\n' + old),
                 encoding="utf-8", newline="\n")
