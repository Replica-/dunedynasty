"""Reading the Dune II data files."""
import struct

import numpy as np


def pak(data, name):
    d = open("%s/%s.PAK" % (data, name), "rb").read()
    first, = struct.unpack_from("<I", d, 0)
    p, entries = 0, []
    while p < first:
        o, = struct.unpack_from("<I", d, p)
        if o == 0:
            break
        e = d.index(b"\0", p + 4)
        entries.append((d[p + 4:e].decode().upper(), o))
        p = e + 1
    ends = [o for _, o in entries[1:]] + [len(d)]
    return {n: d[o:e] for (n, o), e in zip(entries, ends)}


def format80(src, limit):
    dst, p = bytearray(), 0
    while len(dst) < limit:
        f = src[p]; p += 1
        if f & 0x80 == 0:
            n, o = (f >> 4) + 3, ((f & 15) << 8) + src[p]; p += 1
            for _ in range(n):
                dst.append(dst[-o])
        elif f == 0x80:
            break
        elif f == 0xFE:
            n, v = struct.unpack_from("<HB", src, p); p += 3
            dst += bytes([v]) * n
        elif f == 0xFF or f & 0x40:
            if f == 0xFF:
                n, o = struct.unpack_from("<HH", src, p); p += 4
            else:
                n, (o,) = (f & 63) + 3, struct.unpack_from("<H", src, p); p += 2
            for i in range(n):
                dst.append(dst[o + i])
        else:
            n = f & 63
            dst += src[p:p + n]; p += n
    return bytes(dst[:limit])


def format40(dst, src):
    q = p = 0
    while True:
        f = src[p]; p += 1
        if f == 0:
            n, v = src[p], src[p + 1]; p += 2
            for _ in range(n):
                dst[q] ^= v; q += 1
        elif f & 0x80 == 0:
            for _ in range(f):
                dst[q] ^= src[p]; q += 1; p += 1
        elif f != 0x80:
            q += f & 0x7F
        else:
            f, = struct.unpack_from("<H", src, p); p += 2
            if f == 0:
                return
            if f & 0x8000 == 0:
                q += f
            elif f & 0x4000 == 0:
                for _ in range(f & 0x3FFF):
                    dst[q] ^= src[p]; q += 1; p += 1
            else:
                v = src[p]; p += 1
                for _ in range(f & 0x3FFF):
                    dst[q] ^= v; q += 1


def wsa(d):
    n, w, h, size, extra = struct.unpack_from("<5H", d, 0)
    offs = struct.unpack_from("<%dI" % (n + 2), d, 10)
    if offs[n] != len(d) and offs[n + 1] != len(d):      # The older header has no fifth word.
        offs = struct.unpack_from("<%dI" % (n + 2), d, 8)
    buf, frames = bytearray(w * h), []
    for i in range(n):
        if offs[i]:
            format40(buf, format80(d[offs[i]:], 65535))
        frames.append(np.frombuffer(bytes(buf), np.uint8).reshape(h, w))
    return frames


def shp(d):
    n, = struct.unpack_from("<H", d, 0)
    first, = struct.unpack_from("<I", d, 2)
    wide = first < len(d) and struct.unpack_from("<H", d, 4)[0] == 0
    base = 2 if wide else 0
    offs = struct.unpack_from("<%d%s" % (n, "I" if wide else "H"), d, 2)
    res = []
    for o in offs:
        flags, _, w, h, _, size = struct.unpack_from("<HBHBHH", d, o + base)
        p = o + base + 10
        table = None
        if flags & 1:
            table = d[p:p + 16]; p += 16
        raw = d[p:] if flags & 2 else format80(d[p:], size)
        px, q = [], 0
        while len(px) < w * h:
            v = raw[q]; q += 1
            if v == 0:
                px += [0] * raw[q]; q += 1
            else:
                px.append(table[v] if table else v)
        res.append(np.array(px[:w * h], np.uint8).reshape(h, w))
    return res


def palette(d):
    pal = np.frombuffer(d, np.uint8).reshape(-1, 3).astype(int)
    return (pal << 2 | pal >> 4).astype(np.uint8)


def sprites(data):
    """The sprites of the units by the game's numbers, as palette entries, and the palette."""
    dune, res = pak(data, "DUNE"), {}
    for name, start in (("UNITS2.SHP", 111), ("UNITS1.SHP", 151), ("UNITS.SHP", 238)):
        for i, s in enumerate(shp(dune[name])):
            res[start + i] = s
    return res, palette(dune["IBM.PAL"])
