"""Bench tool for the charm over USB. Needs only pyserial.

  python tools/charm.py info
  python tools/charm.py shot out.png
  python tools/charm.py run "!tilt 0.7 0.7 0 2000" wait:0.5 shot:a.png '{"total":1,"running":1,"waiting":0}' shot:b.png

Each argument to `run` is a line to send, `wait:SECONDS`, or `shot:FILE.png`.
Set CHARM_PORT to pick a port; otherwise the first Espressif USB device is used.
"""
import os
import struct
import sys
import time
import zlib

import serial
from serial.tools import list_ports


def find_port():
    if os.environ.get("CHARM_PORT"):
        return os.environ["CHARM_PORT"]
    for p in list_ports.comports():
        if p.vid == 0x303A:
            return p.device
    sys.exit("No Espressif USB device found")


def png(path, w, h, rgb565, zoom=2):
    rows = bytearray()
    for y in range(h):
        row = bytearray()
        for x in range(w):
            v = rgb565[2 * (y * w + x)] | rgb565[2 * (y * w + x) + 1] << 8
            r, g, b = v >> 11, v >> 5 & 63, v & 31
            row += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)) * zoom
        rows += (b"\0" + row) * zoom

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w * zoom, h * zoom, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(rows), 6)))
        f.write(chunk(b"IEND", b""))


class Charm:
    def __init__(self):
        self.s = serial.Serial()
        self.s.port = find_port()
        self.s.baudrate = 115200
        self.s.timeout = 0.2
        # Opening the port must not pulse the reset lines.
        self.s.dtr = False
        self.s.rts = False
        self.s.open()

    def send(self, line):
        self.s.write(line.encode() + b"\n")

    def drain(self, secs):
        end = time.time() + secs
        while time.time() < end:
            line = self.s.readline()
            if line:
                print(line.decode("utf8", "replace").rstrip())

    def shot(self, path):
        self.send("!shot")
        end = time.time() + 5
        while time.time() < end:
            line = self.s.readline()
            if line.startswith(b"SHOT "):
                w, h = map(int, line.split()[1:3])
                need, buf = w * h * 2, b""
                while len(buf) < need and time.time() < end:
                    buf += self.s.read(need - len(buf))
                if len(buf) < need:
                    sys.exit(f"screenshot cut short: {len(buf)}/{need}")
                png(path, w, h, buf)
                return
            if line:
                print(line.decode("utf8", "replace").rstrip())
        sys.exit("no screenshot received")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    cmd, args = sys.argv[1], sys.argv[2:]
    c = Charm()
    if cmd == "info":
        c.send("!info")
        c.drain(0.8)
    elif cmd == "shot":
        c.shot(args[0] if args else "shot.png")
    elif cmd == "run":
        for a in args:
            if a.startswith("wait:"):
                c.drain(float(a[5:]))
            elif a.startswith("shot:"):
                c.shot(a[5:])
            else:
                c.send(a)
        c.drain(0.4)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
