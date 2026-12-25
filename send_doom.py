"""Send the DOOM game data to a badge that runs the DOOM firmware: python send_doom.py ADDRESS DOOM.DAT

The badge must be on Settings > Update. Only the game data area is written; the firmware, the settings and
the update loader are out of reach of these commands. Blocks that are already right are skipped, so after a
broken connection just run it again. Needs the qix-ble package of ElectronicCats/jieli-ble-badge-research.
"""
import struct
import sys
import time
import zlib
from pathlib import Path

ADDR, END, SECTOR, BLOCK, PIECE = 0x103000, 0x1CB000, 0x1000, 0x10000, 1024
ERASE, WRITE, CRC = 0xD0, 0xD1, 0xD5
BLANK = zlib.crc32(b"\xff" * SECTOR)


class Refused(Exception):
    pass


class Sender:
    """t needs write_fd02_raw(bytes), recv_frame(timeout) and drain(), like qix_ble's QixTransport."""

    def __init__(self, t, frame, timeout=3.0):
        self.t, self.frame, self.timeout = t, frame, timeout

    def ask(self, cmd, payload, check, tries=5):
        for n in range(tries):
            self.t.drain()
            raw = self.frame(flags=0, cmd=cmd, payload=payload).encode()
            if n:
                raw = bytes(1220) + raw         # pushes half a frame out of the badge's 1100-byte buffer
            size = max(20, min(244, getattr(getattr(self.t, "_client", None), "mtu_size", 247) - 3))
            for i in range(0, len(raw), size):
                self.t.write_fd02_raw(raw[i:i + size])
            end = time.monotonic() + self.timeout
            while (left := end - time.monotonic()) > 0:
                f = self.t.recv_frame(timeout=left)
                if f is None:
                    break
                if f.cmd != cmd + 8 or len(f.payload) < 5:
                    continue
                if f.payload[0] == 2:
                    raise Refused("the badge refused. Open Settings > Update on it and unplug the cable.")
                value = struct.unpack("<I", f.payload[1:5])[0]
                if f.payload[0] == 0 and check(value):
                    return value
                if f.payload[0] == 1:
                    break                       # flash error: ask again
        raise TimeoutError("no usable answer from the badge")

    def crc(self, addr, size):
        return self.ask(CRC, struct.pack("<II", addr, size), lambda v: True)

    def sector(self, addr, data):
        for _ in range(4):
            have = self.crc(addr, SECTOR)
            if have == zlib.crc32(data):
                return
            if have != BLANK:
                self.ask(ERASE, struct.pack("<II", addr, SECTOR), lambda v: v == addr)
            for o in range(0, SECTOR, PIECE):
                piece = data[o:o + PIECE]
                if piece != b"\xff" * PIECE:
                    self.ask(WRITE, struct.pack("<I", addr + o) + piece, lambda v: v == addr + o + PIECE)
        if self.crc(addr, SECTOR) != zlib.crc32(data):
            raise OSError(f"the badge does not keep the data at 0x{addr:x}")

    def send(self, data, progress=lambda done, total: None):
        assert ADDR + len(data) <= END, "too big for the badge"
        data += b"\xff" * (-len(data) % SECTOR)
        for b in range(0, len(data), BLOCK):
            block = data[b:b + BLOCK]
            if self.crc(ADDR + b, len(block)) != zlib.crc32(block):
                for o in range(0, len(block), SECTOR):
                    self.sector(ADDR + b + o, block[o:o + SECTOR])
                    progress(b + o + SECTOR, len(data))
            progress(b + len(block), len(data))
        for b in range(0, len(data), BLOCK):
            if self.crc(ADDR + b, len(data[b:b + BLOCK])) != zlib.crc32(data[b:b + BLOCK]):
                raise OSError("the final check failed. Run it again.")


def main():
    from qix_ble.frame import QixFrame
    from qix_ble.transport import QixTransport
    sys.stdout.reconfigure(encoding="utf-8")
    mac, data = sys.argv[1].upper(), Path(sys.argv[2]).read_bytes()
    if data[:4] != b"DMCD" or struct.unpack_from("<I", data, 12)[0] != len(data):
        sys.exit("STOPPED: that is not a complete DOOM.DAT. Nothing was sent.")
    t0, shown = time.monotonic(), [-1]

    def progress(done, total):
        n = done * 100 // total
        if n > shown[0]:
            shown[0] = n
            print(f"\r  {n}%  {int(time.monotonic() - t0)} s ", end="", flush=True)

    bad = 0                                     # broken connections in a row that brought nothing
    while bad < 5:
        before = shown[0]
        try:
            with QixTransport(mac) as t:
                s = Sender(t, QixFrame)
                try:
                    s.crc(ADDR, SECTOR)
                except TimeoutError:
                    sys.exit("STOPPED: this badge does not have the DOOM firmware yet. Nothing was sent.")
                s.send(data, progress)
            print("\nDONE. Every block was read back and is right. Press button 1 twice, then choose DOOM.")
            return
        except Refused as e:
            sys.exit(f"\nSTOPPED: {e}")
        except Exception as e:
            print(f"\n{type(e).__name__}: {e}. Connecting again.", flush=True)
            bad = 0 if shown[0] > before else bad + 1
            time.sleep(4)
    sys.exit("STOPPED: too many broken connections. Run it again, it will carry on.")


if __name__ == "__main__":
    main()
