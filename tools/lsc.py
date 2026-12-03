#!/usr/bin/env python3
"""LiveScript Console carts on the computer.

  lsc.py pack   cart.lsc out.lsc.png [--label picture.png]
      The cart as a picture: a PNG with the whole .lsc text inside (an
      "lsCa" chunk, zlib compressed). The picture is the label PNG, as it is
      (any PNG), or a title card made from the cart's title.
  lsc.py unpack cart.lsc.png out.lsc
      The .lsc text back out of a picture cart.
  lsc.py header cart.lsc|cart.lsc.png out.h [name]
      A C header with the cart's text, to build it into a sketch.
  lsc.py bytes  file out.h name
      Any file as a C byte array (a picture cart to load with Console::load).
  lsc.py info   cart.lsc|cart.lsc.png
      The title and the size of each section.

The console reads and writes the same files (Console::load/writePng).
"""
import struct
import sys
import zlib

SIG = b'\x89PNG\r\n\x1a\n'


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)


def chunks(png):
    if png[:8] != SIG:
        raise SystemExit('not a PNG')
    at = 8
    while at + 12 <= len(png):
        n, = struct.unpack('>I', png[at:at + 4])
        kind = png[at + 4:at + 8]
        yield kind, png[at + 8:at + 8 + n]
        at += 12 + n
        if kind == b'IEND':
            break


def cart_of_png(png):
    for kind, data in chunks(png):
        if kind == b'lsCa':
            method = data[0]
            n, = struct.unpack('>I', data[1:5])
            text = data[5:5 + n] if method == 0 else zlib.decompress(data[5:])
            if len(text) != n:
                raise SystemExit('the cart in the PNG is damaged')
            return text
    raise SystemExit('no cart in this PNG')


def read_cart(path):
    data = open(path, 'rb').read()
    return cart_of_png(data) if data[:8] == SIG else data


def png_indexed(w, h, pixels, pal):
    """A PNG of w x h palette indices; pal is a list of 0xRRGGBB."""
    raw = b''.join(b'\x00' + bytes(pixels[y * w:(y + 1) * w]) for y in range(h))
    plte = b''.join(struct.pack('>I', c)[1:] for c in pal)
    return (SIG + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 3, 0, 0, 0)) + chunk(b'PLTE', plte)
            + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


# the console's 3x5 font, for the title card: ASCII 32-126, 5 rows of 3 bits
FONT = [
    0x0000, 0x2482, 0x5a00, 0x5f7d, 0x3c9e, 0x52a5, 0x2aab, 0x2400, 0x1491, 0x4494, 0x0aa8, 0x05d0,
    0x0014, 0x01c0, 0x0002, 0x12a4, 0x7b6f, 0x2c97, 0x73e7, 0x72cf, 0x5bc9, 0x79cf, 0x79ef, 0x7292,
    0x7bef, 0x7bcf, 0x0410, 0x0414, 0x1511, 0x0e38, 0x4454, 0x7282, 0x7be3, 0x2bed, 0x6bae, 0x3923,
    0x6b6e, 0x79a7, 0x79a4, 0x396b, 0x5bed, 0x7497, 0x126a, 0x5bad, 0x4927, 0x5fed, 0x6b6d, 0x2b6a,
    0x6ba4, 0x2b73, 0x6bad, 0x388e, 0x7492, 0x5b6f, 0x5b6a, 0x5bfd, 0x5aad, 0x5a92, 0x72a7, 0x3493,
    0x4889, 0x6496, 0x2a00, 0x0007, 0x4400, 0x2bed, 0x6bae, 0x3923, 0x6b6e, 0x79a7, 0x79a4, 0x396b,
    0x5bed, 0x7497, 0x126a, 0x5bad, 0x4927, 0x5fed, 0x6b6d, 0x2b6a, 0x6ba4, 0x2b73, 0x6bad, 0x388e,
    0x7492, 0x5b6f, 0x5b6a, 0x5bfd, 0x5aad, 0x5a92, 0x72a7, 0x3593, 0x2492, 0x64d6, 0x0780,
]


def text_into(pix, w, s, x, y, c, k):
    for ch in s:
        o = ord(ch)
        g = FONT[(o if 32 <= o <= 126 else 63) - 32]
        for r in range(5):
            for b in range(3):
                if g >> ((4 - r) * 3 + 2 - b) & 1:
                    for j in range(k):
                        for i in range(k):
                            pix[(y + r * k + j) * w + x + b * k + i] = c
        x += 4 * k


def title_card(title):
    w, h = 400, 240
    pix = [1] * (w * h)
    t = title.upper()[:24]
    k = 4 if len(t) <= 22 else 3
    text_into(pix, w, t, (w - (len(t) * 4 - 1) * k) // 2, 100, 7, k)
    text_into(pix, w, 'LIVESCRIPT CONSOLE', (w - 71) // 2, 200, 5, 1)
    pal = [0x000000, 0x14121d, 0, 0, 0, 0xa7a2b8, 0, 0xffffff] + [0] * 248
    return png_indexed(w, h, pix, pal)


def title_of(text):
    for line in text.split(b'\n')[:4]:
        if line.startswith(b'title '):
            return line[6:].strip().decode()
    return 'untitled'


def pack(cart_path, out_path, label_path=None):
    text = read_cart(cart_path)
    picture = open(label_path, 'rb').read() if label_path else title_card(title_of(text))
    out = SIG
    idat = b''
    for kind, data in chunks(picture):
        if kind in (b'IEND', b'lsCa'):
            continue
        if kind == b'IDAT':
            # gathered, and compressed again at the end: a picture written by
            # the board (shot, export) has its pixels stored, not compressed
            idat += data
            continue
        if idat:
            out += chunk(b'IDAT', zlib.compress(zlib.decompress(idat), 9))
            idat = b''
        out += chunk(kind, data)
    if idat:
        out += chunk(b'IDAT', zlib.compress(zlib.decompress(idat), 9))
    out += chunk(b'lsCa', b'\x01' + struct.pack('>I', len(text)) + zlib.compress(text, 9))
    out += chunk(b'IEND', b'')
    open(out_path, 'wb').write(out)
    print(f'{out_path}: {len(out)} bytes, the cart {len(text)} bytes inside')


def header(cart_path, out_path, name=None):
    text = read_cart(cart_path).decode()
    name = name or 'cart'
    if ')LSC"' in text:
        raise SystemExit('the cart contains )LSC" and cannot go in a raw string')
    with open(out_path, 'w') as f:
        f.write(f'// {title_of(text.encode())}, made with tools/lsc.py from {cart_path.split("/")[-1]}\n')
        f.write(f'static const char {name}[] = R"LSC({text})LSC";\n')
    print(f'{out_path}: {len(text)} bytes of cart')


def to_bytes(path, out_path, name):
    data = open(path, 'rb').read()
    with open(out_path, 'w') as f:
        f.write(f'// {path.split("/")[-1]}, {len(data)} bytes, made with tools/lsc.py\n')
        f.write(f'static const uint8_t {name}[{len(data)}] = {{\n')
        for i in range(0, len(data), 20):
            f.write('    ' + ', '.join(str(b) for b in data[i:i + 20]) + ',\n')
        f.write('};\n')
    print(f'{out_path}: {len(data)} bytes')


def info(path):
    text = read_cart(path)
    print('title:', title_of(text))
    section, counts = None, {}
    for line in text.split(b'\n'):
        if line.startswith(b'__') and line.split(b' ')[0].endswith(b'__'):
            section = line.split(b' ')[0].decode()
            counts[section] = [0, 0]
            continue
        if section:
            counts[section][0] += 1
            counts[section][1] += len(line) + 1
    for k, (n, b) in counts.items():
        print(f'{k:10} {n:5} lines {b:7} bytes')


def main(a):
    if len(a) >= 3 and a[0] == 'pack':
        label = a[a.index('--label') + 1] if '--label' in a else None
        pack(a[1], a[2], label)
    elif len(a) == 3 and a[0] == 'unpack':
        open(a[2], 'wb').write(cart_of_png(open(a[1], 'rb').read()))
        print(f'{a[2]}: written')
    elif len(a) in (3, 4) and a[0] == 'header':
        header(a[1], a[2], a[3] if len(a) == 4 else None)
    elif len(a) == 4 and a[0] == 'bytes':
        to_bytes(a[1], a[2], a[3])
    elif len(a) == 2 and a[0] == 'info':
        info(a[1])
    else:
        print(__doc__)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
