"""Generates res/mistyshot.ico (pure Python, no dependencies).

Design: a sun rising behind bands of mist, on a rounded violet square.
Usage: python3 tools/make_icon.py res/mistyshot.ico
"""
import math, struct, sys, zlib


def clamp(x, a=0.0, b=1.0):
    return a if x < a else b if x > b else x


def mix(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(len(a)))


def hexc(h):
    return tuple(int(h[i:i + 2], 16) / 255 for i in (1, 3, 5))


def sd_round_rect(u, v, half, r):
    qx, qy = abs(u) - half + r, abs(v) - half + r
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def fill(d, aa):  # coverage from a signed distance
    return clamp(0.5 - d / aa)


INDIGO, VIOLET = hexc("#231c46"), hexc("#6a4fc0")
WHITE, WARM, GLOW = (1, 1, 1), hexc("#fff2d6"), hexc("#ffb98a")
MIST = [(hexc("#e6dcff"), 0.95), (hexc("#c8bcf7"), 0.83), (hexc("#a99cf0"), 0.71)]


def icon(u, v, aa):
    a = fill(sd_round_rect(u, v, 0.92, 0.3), aa)
    c = mix(VIOLET, INDIGO, clamp((1 - v) / 2))
    sr = math.hypot(u, v + 0.05)
    c = mix(c, GLOW, clamp(1 - sr / 0.75) ** 2 * 0.6)
    c = mix(c, mix(WHITE, WARM, clamp(sr / 0.3)), fill(sr - 0.3, aa))
    for i, y in enumerate((0.12, 0.36, 0.6)):
        wave = y + 0.05 * math.sin(u * 4 + i * 1.7)
        col, op = MIST[i]
        c = mix(c, col, fill(abs(v - wave) - 0.075, aa) * op)
    return c + (a,)


def png(size):
    ss = 4 if size <= 48 else 3
    aa = 2.0 / size
    rows = []
    for y in range(size):
        row = bytearray([0])
        for x in range(size):
            acc = [0.0] * 4
            for sy in range(ss):
                for sx in range(ss):
                    u = (x + (sx + .5) / ss) / size * 2 - 1
                    v = (y + (sy + .5) / ss) / size * 2 - 1
                    r, g, b, al = icon(u, v, aa)
                    acc[0] += r * al; acc[1] += g * al; acc[2] += b * al; acc[3] += al
            al = acc[3] / (ss * ss)
            rgb = [acc[i] / acc[3] if acc[3] else 0 for i in range(3)]
            row += bytes(int(clamp(c) * 255 + .5) for c in rgb) + bytes([int(al * 255 + .5)])
        rows.append(bytes(row))
    raw = zlib.compress(b"".join(rows), 9)

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", raw) + chunk(b"IEND", b""))


sizes = [16, 20, 24, 32, 40, 48, 64, 256]
images = [png(s) for s in sizes]
out = struct.pack("<HHH", 0, 1, len(sizes))
offset = 6 + 16 * len(sizes)
for s, data in zip(sizes, images):
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(data), offset)
    offset += len(data)
open(sys.argv[1], "wb").write(out + b"".join(images))
