"""Texture helpers for the Laxe Lore port: decode Gamebryo NiPixelData / DDS (DXT1/3/5,
RGB, RGBA) to RGBA and write plain TGA files the game reads."""
import struct


def _565(c):
    r = (c >> 11) & 31
    g = (c >> 5) & 63
    b = c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def _color_block(b, o, four):
    c0, c1, bits = struct.unpack_from('<HHI', b, o)
    p0, p1 = _565(c0), _565(c1)
    if c0 > c1 or four:
        pal = (p0 + (255,), p1 + (255,),
               tuple((2 * p0[i] + p1[i]) // 3 for i in range(3)) + (255,),
               tuple((p0[i] + 2 * p1[i]) // 3 for i in range(3)) + (255,))
    else:
        pal = (p0 + (255,), p1 + (255,), tuple((p0[i] + p1[i]) // 2 for i in range(3)) + (255,), (0, 0, 0, 0))
    return [pal[(bits >> (2 * k)) & 3] for k in range(16)]


def decode(fmt, w, h, data, off=0):
    """fmt: 'dxt1', 'dxt3', 'dxt5', 'rgb', 'rgba', 'bgr', 'bgra'. Returns RGBA bytes, top row first."""
    out = bytearray(w * h * 4)
    if fmt in ('rgb', 'rgba', 'bgr', 'bgra'):
        n = 4 if fmt.endswith('a') else 3
        src = data[off:off + w * h * n]
        if fmt == 'rgba':
            out[:] = src
        elif fmt == 'bgra':
            out[0::4] = src[2::4]; out[1::4] = src[1::4]; out[2::4] = src[0::4]; out[3::4] = src[3::4]
        elif fmt == 'rgb':
            out[0::4] = src[0::3]; out[1::4] = src[1::3]; out[2::4] = src[2::3]; out[3::4] = b'\xff' * (w * h)
        else:
            out[0::4] = src[2::3]; out[1::4] = src[1::3]; out[2::4] = src[0::3]; out[3::4] = b'\xff' * (w * h)
        return bytes(out)
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    step = 8 if fmt == 'dxt1' else 16
    o = off
    for by in range(bh):
        for bx in range(bw):
            if fmt == 'dxt1':
                px = _color_block(data, o, False)
            else:
                px = _color_block(data, o + 8, True)
                if fmt == 'dxt3':
                    a = int.from_bytes(data[o:o + 8], 'little')
                    px = [p[:3] + (((a >> (4 * k)) & 15) * 17,) for k, p in enumerate(px)]
                else:
                    a0, a1 = data[o], data[o + 1]
                    bits = int.from_bytes(data[o + 2:o + 8], 'little')
                    if a0 > a1:
                        al = [a0, a1] + [((6 - i) * a0 + (1 + i) * a1) // 7 for i in range(6)]
                    else:
                        al = [a0, a1] + [((4 - i) * a0 + (1 + i) * a1) // 5 for i in range(4)] + [0, 255]
                    px = [p[:3] + (al[(bits >> (3 * k)) & 7],) for k, p in enumerate(px)]
            o += step
            for k in range(16):
                x, y = bx * 4 + (k & 3), by * 4 + (k >> 2)
                if x < w and y < h:
                    q = (y * w + x) * 4
                    out[q:q + 4] = bytes(px[k])
    return bytes(out)


def from_pixel_data(nif, pd):
    """RGBA of mip 0 of a parsed NiPixelData block (llnif), or None."""
    fmt = {4: 'dxt1', 5: 'dxt3', 6: 'dxt5', 0: 'rgb', 1: 'rgba'}.get(pd['format'])
    if not fmt or not pd['mips']:
        return None
    w, h, mo = pd['mips'][0]
    return w, h, decode(fmt, w, h, nif.raw, pd['data_off'] + mo)


def from_dds(b):
    if b[:4] != b'DDS ':
        return None
    h, w = struct.unpack_from('<II', b, 12)
    flags, four = struct.unpack_from('<I4s', b, 80)
    bits, rm, gm, bm, am = struct.unpack_from('<5I', b, 88)
    if flags & 4:
        fmt = {b'DXT1': 'dxt1', b'DXT3': 'dxt3', b'DXT5': 'dxt5'}.get(four)
    elif bits == 32:
        fmt = 'bgra' if rm == 0xFF0000 else 'rgba'
    elif bits == 24:
        fmt = 'bgr' if rm == 0xFF0000 else 'rgb'
    else:
        fmt = None
    if not fmt:
        return None
    return w, h, decode(fmt, w, h, b, 128)


def from_tga(b):
    idl, cmt, it = b[0], b[1], b[2]
    w, h, bpp, desc = struct.unpack_from('<HHBB', b, 12)
    if it != 2 or bpp not in (24, 32):
        return None
    o = 18 + idl
    rgba = bytearray(decode('bgra' if bpp == 32 else 'bgr', w, h, b, o))
    if not desc & 0x20:
        rows = [rgba[y * w * 4:(y + 1) * w * 4] for y in range(h)]
        rgba = b''.join(reversed(rows))
    return w, h, bytes(rgba)


def from_bmp(b):
    if b[:2] != b'BM':
        return None
    off = struct.unpack_from('<I', b, 10)[0]
    w, h = struct.unpack_from('<ii', b, 18)
    bpp = struct.unpack_from('<H', b, 28)[0]
    if bpp not in (24, 32):
        return None
    n = bpp // 8
    stride = (w * n + 3) & ~3
    out = bytearray()
    rows = range(abs(h) - 1, -1, -1) if h > 0 else range(abs(h))
    for y in rows:
        row = b[off + y * stride: off + y * stride + w * n]
        out += decode('bgra' if n == 4 else 'bgr', w, 1, row)
    return w, abs(h), bytes(out)


def half(w, h, rgba):
    nw, nh = max(1, w // 2), max(1, h // 2)
    out = bytearray(nw * nh * 4)
    for y in range(nh):
        r0 = (2 * y) * w * 4
        r1 = min(2 * y + 1, h - 1) * w * 4
        for x in range(nw):
            a = r0 + 8 * x
            b = a + 4 if 2 * x + 1 < w else a
            c = r1 + 8 * x
            d = c + 4 if 2 * x + 1 < w else c
            q = (y * nw + x) * 4
            for i in range(4):
                out[q + i] = (rgba[a + i] + rgba[b + i] + rgba[c + i] + rgba[d + i] + 2) >> 2
    return nw, nh, bytes(out)


def alpha_kind(rgba):
    """0 opaque, 1 cut-out (alpha mostly 0/255), 2 soft alpha."""
    a = rgba[3::4]
    if min(a) >= 250:
        return 0
    mid = sum(1 for v in a if 16 < v < 240)
    return 1 if mid < len(a) // 20 else 2


def write_tga(path, w, h, rgba, alpha):
    n = 4 if alpha else 3
    hdr = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, w, h, 8 * n, 0x20 | (8 if alpha else 0))
    px = bytearray(w * h * n)
    px[0::n] = rgba[2::4]
    px[1::n] = rgba[1::4]
    px[2::n] = rgba[0::4]
    if alpha:
        px[3::n] = rgba[3::4]
    with open(path, 'wb') as fp:
        fp.write(hdr + bytes(px))
