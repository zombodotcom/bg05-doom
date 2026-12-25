"""PC test of send_doom.py against a simulated badge: python test_send_doom.py DOOM.DAT (with qix_ble's python)"""
import random, struct, sys, zlib
from pathlib import Path
from qix_ble.frame import QixFrame
import send_doom as sd

data = Path(sys.argv[1]).read_bytes()


class Badge:
    """The rules of qix_raw_flash.c and qix_ota_server_rx_feed(), plus trouble."""
    def __init__(self, flash, seed=0, lose=0.0, spoil=0.0, drop=0, update_screen=True):
        self.f, self.r, self.lose, self.spoil, self.drop, self.ok = flash, random.Random(seed), lose, spoil, drop, update_screen
        self.rx, self.out, self.n, self.touched = bytearray(), [], 0, set()

    def drain(self): self.out.clear()
    def recv_frame(self, timeout): return self.out.pop(0) if self.out else None

    def write_fd02_raw(self, d):
        assert len(d) <= 244
        self.n += 1
        if self.drop and self.n % self.drop == 0: raise OSError("link lost")
        if self.r.random() < self.lose: return
        if len(self.rx) + len(d) > 1100: self.rx.clear()
        self.rx += d
        while True:
            f, self.rx = QixFrame.from_bytes_stream(self.rx)
            if f is None: return
            self.handle(f.cmd, f.payload)

    def reply(self, cmd, st, v):
        if self.r.random() >= self.lose: self.out.append(QixFrame(0, cmd + 8, bytes([st]) + struct.pack("<I", v)))

    def handle(self, cmd, p):
        a = struct.unpack_from("<I", p)[0]
        if cmd in (0xD0, 0xD1) and not self.ok: return self.reply(cmd, 2, 0)
        n = len(p) - 4 if cmd == 0xD1 else struct.unpack_from("<I", p, 4)[0]
        assert 0x103000 <= a and a + n <= 0x1CB000, "outside the data area"
        if cmd == 0xD0:
            assert a % 4096 == 0 and n == 4096
            self.f[a:a + n] = b"\xff" * n; self.touched.add(a)
        elif cmd == 0xD1:
            assert a // 4096 == (a + n - 1) // 4096
            d = bytearray(p[4:])
            if self.r.random() < self.spoil: d[self.r.randrange(n)] ^= 1
            for i, c in enumerate(d): self.f[a + i] &= c
            self.touched.add(a & ~4095); return self.reply(cmd, 0, a + n)
        elif cmd == 0xD5:
            return self.reply(cmd, 0, zlib.crc32(self.f[a:a + n]))
        self.reply(cmd, 0, a)


def run(name, before, **kw):
    f = bytearray(before); n = 0; b = None
    for n in range(1, 200):
        b = Badge(f, seed=n, **kw)
        try:
            sd.Sender(b, QixFrame, timeout=0.01).send(data); break
        except OSError as e:
            if "link" not in str(e): raise
    assert f[0x103000:0x103000 + len(data)] == data and f[:0x103000] == before[:0x103000]
    end = 0x103000 + (len(data) + 4095) // 4096 * 4096
    assert f[end:] == before[end:]
    print(f"ok: {name}: {n} connection(s), {len(b.touched)} sectors changed in the last one")
    return f


rnd = random.Random(1).randbytes(0x200000)
done = run("clean badge", rnd)
run("already sent", done)
run("lost packets", rnd, lose=0.02)
run("bad writes", rnd, spoil=0.02)
run("broken connections", rnd, drop=900)
try:
    sd.Sender(Badge(bytearray(rnd), update_screen=False), QixFrame, timeout=0.01).send(data); raise SystemExit("FAIL")
except sd.Refused as e:
    print("ok: not on the Update screen:", e)
