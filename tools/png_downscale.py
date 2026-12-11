#!/usr/bin/env python3
"""Downscale a PNG (box filter) without PIL, for DS texture conversion.

The KayKit atlas is 1024x1024 RGBA; the DS wants 256x256 at 8bpp, and the
texture is hand-painted so a box filter keeps the painted shading intact far
better than nearest-neighbour.

Usage: png_downscale.py in.png out.png 256
"""
import struct
import sys
import zlib


def read_png(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos, idat, ihdr = 8, b"", None
    while pos < len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        if ctype == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", chunk)
        elif ctype == b"IDAT":
            idat += chunk
        elif ctype == b"IEND":
            break
        pos += 12 + length
    w, h, depth, color, comp, filt, inter = ihdr
    assert depth == 8 and inter == 0, f"unsupported PNG (depth {depth}, interlace {inter})"
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[color]
    raw = zlib.decompress(idat)

    stride = w * ch
    out = bytearray(h * stride)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]; p += 1
        line = bytearray(raw[p:p + stride]); p += stride
        if f == 1:
            for i in range(ch, stride):
                line[i] = (line[i] + line[i - ch]) & 0xFF
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif f == 3:
            for i in range(stride):
                left = line[i - ch] if i >= ch else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif f == 4:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                b = prev[i]
                c = prev[i - ch] if i >= ch else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, ch, out


def write_png(path, w, h, ch, pixels):
    color = {1: 0, 2: 4, 3: 2, 4: 6}[ch]
    raw = b"".join(b"\x00" + bytes(pixels[y * w * ch:(y + 1) * w * ch]) for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as fh:
        fh.write(b"\x89PNG\r\n\x1a\n")
        fh.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, color, 0, 0, 0)))
        fh.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        fh.write(chunk(b"IEND", b""))


def main():
    src, dst, size = sys.argv[1], sys.argv[2], int(sys.argv[3])
    w, h, ch, px = read_png(src)
    print(f"{src}: {w}x{h} {ch}ch")
    assert w % size == 0 and h % size == 0, "pick a size that divides evenly"
    sx, sy = w // size, h // size
    out = bytearray(size * size * ch)
    for y in range(size):
        for x in range(size):
            acc = [0] * ch
            for j in range(sy):
                row = ((y * sy + j) * w + x * sx) * ch
                for i in range(sx):
                    for c in range(ch):
                        acc[c] += px[row + i * ch + c]
            n = sx * sy
            base = (y * size + x) * ch
            for c in range(ch):
                out[base + c] = acc[c] // n
    write_png(dst, size, size, ch, out)
    print(f"wrote {dst}: {size}x{size}")


if __name__ == "__main__":
    main()
