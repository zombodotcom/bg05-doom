"""Store the lock screen picture at 96x96 instead of 144x144 to make room (saves 23 KB).
The badge already stretches it to fill the screen. Usage: python shrink_lock_image.py <sdk>/SDK"""
import re
import sys
from pathlib import Path

A, B = 144, 96
p = Path(sys.argv[1]) / "apps/common/ui/lvgl_v8/lock_wallpaper.h"
s = p.read_text(encoding="utf-8")
m = re.search(r"static const uint8_t lock_wallpaper_map\[(\d+)\] = \{(.*?)\};", s, re.S)
if int(m[1]) == B * B * 2:
    sys.exit("already 96x96")
v = [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", m[2])]
assert len(v) == int(m[1]) == A * A * 2
px = [v[i] | v[i + 1] << 8 for i in range(0, len(v), 2)]
rgb = [(c >> 11, c >> 5 & 63, c & 31) for c in px]


def weights(i):                       # area average, in thirds of a source pixel's overlap
    a, b = i * A, (i + 1) * A
    return [(k, min(b, (k + 1) * B) - max(a, k * B)) for k in range(a // B, (b + B - 1) // B)]


out = []
for y in range(B):
    for x in range(B):
        t, n = [0, 0, 0], 0
        for j, wy in weights(y):
            for i, wx in weights(x):
                w = wx * wy
                n += w
                for c in range(3):
                    t[c] += rgb[j * A + i][c] * w
        r, g, b = ((c + n // 2) // n for c in t)
        c = r << 11 | g << 5 | b
        out += [c & 255, c >> 8]
rows = "".join("    " + "".join("0x%02x," % c for c in out[i:i + 16]) + "\n" for i in range(0, len(out), 16))
s = s[:m.start()] + "static const uint8_t lock_wallpaper_map[%d] = {\n%s};" % (len(out), rows) + s[m.end():]
for a, b in (("#define LOCK_WP_W 144", "#define LOCK_WP_W 96"), ("#define LOCK_WP_H 144", "#define LOCK_WP_H 96"),
             (".header.w = 144", ".header.w = 96"), (".header.h = 144", ".header.h = 96"),
             (".data_size = 41472", ".data_size = %d" % len(out))):
    assert s.count(a) == 1, a
    s = s.replace(a, b)
p.write_text(s, encoding="utf-8", newline="\n")
print("lock picture stored at 96x96,", len(out), "bytes")
