"""Generates res/mistyshot.ico (pure Python, no dependencies)."""
import math, struct, sys, zlib

def png(size):
    ss = 4
    rows = []
    for y in range(size):
        row = bytearray([0])
        for x in range(size):
            acc = [0.0] * 4
            for sy in range(ss):
                for sx in range(ss):
                    u = (x + (sx + .5) / ss) / size * 2 - 1
                    v = (y + (sy + .5) / ss) / size * 2 - 1
                    r = math.hypot(u, v)
                    if r > .94:
                        continue
                    t = (v + 1) / 2  # mist gradient: lilac top -> blue bottom
                    c = [178 - 60 * t, 150 - 20 * t, 255 - 15 * t]
                    # soft fog bands
                    band = .5 + .5 * math.sin((v * 7 + math.sin(u * 3) * .8))
                    c = [ci + 18 * band for ci in c]
                    if .30 < r < .46:  # lens ring
                        c = [250, 250, 255]
                    elif r <= .30:
                        c = [40 + 30 * (1 - r / .3), 36 + 20 * (1 - r / .3), 80 + 60 * (1 - r / .3)]
                        if math.hypot(u + .1, v + .1) < .08:
                            c = [255, 255, 255]
                    for i in range(3):
                        acc[i] += min(255, c[i])
                    acc[3] += 255
            n = ss * ss
            a = acc[3] / n
            px = [acc[i] / max(acc[3] / 255, 1e-6) for i in range(3)] if a else [0, 0, 0]
            row += bytes(int(round(min(255, p))) for p in px) + bytes([int(round(a))])
        rows.append(bytes(row))
    raw = zlib.compress(b"".join(rows), 9)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", raw) + chunk(b"IEND", b""))

sizes = [16, 20, 24, 32, 48, 64, 256]
images = [png(s) for s in sizes]
out = struct.pack("<HHH", 0, 1, len(sizes))
offset = 6 + 16 * len(sizes)
for s, data in zip(sizes, images):
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(data), offset)
    offset += len(data)
open(sys.argv[1], "wb").write(out + b"".join(images))
