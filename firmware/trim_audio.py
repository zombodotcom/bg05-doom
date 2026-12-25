"""Remove the firmware's own sound players. Usage: python trim_audio.py <sdk>/SDK

The badge has a small speaker (and no microphone), but only DOOM uses it: port/doom_sdk.c starts it with the
game. The firmware's own sound calls stay but do nothing, so the low-battery tone cannot reach hardware that
was never set up.
Run once.
"""
import re
import sys
from pathlib import Path

S = Path(sys.argv[1])
out = {}      # written only when every edit worked


def edit(rel, fn):
    p = S / rel
    s = p.read_text(encoding="utf-8", errors="surrogateescape")
    n = fn(s)
    assert n != s, rel + ": nothing changed"
    out[p] = n


def stub(names, value):
    """Make each function return at once."""
    def fn(s):
        for name in names:
            s, k = re.subn(r"(?m)^((?:static )?(?:int|void \*|void) ?%s\([^;{]*\)\s*\{)" % name,
                           r"\1\n    return %s;   /* only DOOM plays sound */" % value, s)
            assert k == 1, (name, k)
        return s
    return fn


P = "audio/interface/player/"
edit(P + "tone_player.c", stub(["play_tone_file", "play_tone_file_callback", "play_tone_files",
                               "play_tone_files_alone", "play_tone_file_alone", "tone_player_add"], "-1"))
edit(P + "ring_player.c", stub(["__play_ring_file", "__play_ring_file_with_calllback"], "-1"))
edit(P + "key_tone_player.c", stub(["play_key_tone_file"], "-1"))
edit(P + "a2dp_player.c", stub(["a2dp_player_open", "a2dp_player_create"], "-1"))
edit(P + "esco_player.c", stub(["esco_player_open", "esco_player_start"], "-1"))
edit("audio/interface/recoder/esco_recoder.c", stub(["esco_recoder_open"], "-1"))


def used(s):
    """Keep only the file system entries of the list that pins modules into the image."""
    keep, block, depth = [], [], 0
    for line in s.splitlines():
        depth += line.startswith("#if")
        if depth:
            block.append(line)
        if line.startswith("#endif"):
            depth -= 1
            if not depth:
                if "_ops" in "".join(block):
                    keep.append("\n".join(block) + "\n")
                block = []
    assert len(keep) >= 6, len(keep)
    return '#include "app_config.h"\n\n' + "\n".join(keep)


edit("apps/watch/sdk_used_list.c", used)


def dac(s):
    assert s.count("\n    audio_dac_initcall();\n") == 1
    return s.replace("\n    audio_dac_initcall();\n", "\n    /* audio_dac_initcall();  done when DOOM starts */\n")


edit("audio/cpu/br35/audio_setup.c", dac)
for p, n in out.items():
    p.write_text(n, encoding="utf-8", errors="surrogateescape", newline="\n")
print("sound code switched off in", len(out), "files")
