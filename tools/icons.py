#!/usr/bin/env python3
"""Draws VistaExt's icons into src/icons (the results are in the repository;
run this only to change them). Needs rsvg-convert and Pillow.

 app-aero   the program's icon on Vista and 7: rounded, with light from above
 app-flat   on 8 and 8.1: flat
 off-*      the same in grey: VistaExt is off
 tray-*     the notification area on 7 and 8, where Windows' own icons are
            white with a soft dark edge (Vista: the coloured ones)
Sizes: Microsoft Learn, "Icons" (16, 32, 48, 256) and "Notification Area"
(16, 20, 24), and those between for 125% and 150%."""
import io, struct, subprocess, sys
from pathlib import Path
from PIL import Image

OUT = Path(__file__).resolve().parent.parent / "src" / "icons"
CHECK = "M{0} {1} L{2} {3} L{4} {5}"


def svg(size, body, defs=""):
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 {size} {size}"><defs>{defs}</defs>{body}</svg>'


def check(s, colour, width, lo=0.0):
    p = CHECK.format(s * .27, s * (.52 + lo), s * .43, s * (.68 + lo), s * .74, s * (.34 + lo))
    return f'<path d="{p}" fill="none" stroke="{colour}" stroke-width="{width}" stroke-linecap="round" stroke-linejoin="round"/>'


def aero(s, on):
    top, mid, low, edge = ("#6db4f5", "#2a7fdc", "#1b5fb8", "#0d3f86") if on else ("#c3c7cc", "#8e949b", "#70767d", "#4d5258")
    m = 0.5 if s <= 24 else s * .04 + .5                 # room for the shadow, on whole pixels
    w = s - 2 * m
    r = max(2.5, s * .17)
    defs = (f'<linearGradient id="g" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{top}"/><stop offset=".5" stop-color="{mid}"/>'
            f'<stop offset=".51" stop-color="{low}"/><stop offset="1" stop-color="{mid}"/></linearGradient>'
            f'<linearGradient id="h" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".62"/><stop offset="1" stop-color="#fff" stop-opacity=".12"/></linearGradient>'
            f'<filter id="b" x="-20%" y="-20%" width="140%" height="150%"><feGaussianBlur stdDeviation="{s * .015}"/></filter>')
    b = ""
    if s >= 32:
        b += f'<rect x="{m}" y="{m + s * .022}" width="{w}" height="{w}" rx="{r}" fill="#000" opacity=".4" filter="url(#b)"/>'
    b += f'<rect x="{m}" y="{m}" width="{w}" height="{w}" rx="{r}" fill="url(#g)" stroke="{edge}" stroke-width="1"/>'
    if s >= 24:
        i = m + 1
        b += f'<rect x="{i}" y="{i}" width="{s - 2 * i}" height="{s - 2 * i}" rx="{r - 1}" fill="none" stroke="#fff" stroke-opacity=".38" stroke-width="1"/>'
    if s >= 32:
        g = m + s * .035
        b += (f'<path d="M{g} {s * .47} V{g + r * .8} Q{g} {g} {g + r * .8} {g} H{s - g - r * .8} Q{s - g} {g} {s - g} {g + r * .8} V{s * .40} '
              f'Q{s * .5} {s * .56} {g} {s * .47} Z" fill="url(#h)"/>')
        b += f'<g opacity=".35" transform="translate(0 {s * .02})">{check(s, "#00224d" if on else "#222", s * .125)}</g>'
    b += check(s, "#fff", max(2.0, s * .12))
    return svg(s, b, defs)


def flat(s, on):
    b = f'<rect x="0" y="0" width="{s}" height="{s}" fill="{"#2672ec" if on else "#7a7f85"}"/>'
    return svg(s, b + check(s, "#fff", max(2.0, s * .10)))


def tray(s, on):
    """white; a soft dark edge keeps it visible on a light taskbar"""
    o, u = (1.0 if on else .5), s / 16
    shape = (f'<rect x="{1.5 * u}" y="{1.5 * u}" width="{13 * u}" height="{13 * u}" rx="{1.5 * u}" fill="none" stroke="COL" stroke-width="{1.15 * u}"/>'
             f'<path d="M{4.4 * u} {8.3 * u} L{7 * u} {10.9 * u} L{11.7 * u} {5.4 * u}" fill="none" stroke="COL" stroke-width="{1.8 * u}" stroke-linecap="square"/>')
    if not on:
        shape = shape.split("<path")[0] + f'<path d="M{5 * u} {5 * u} L{11 * u} {11 * u} M{11 * u} {5 * u} L{5 * u} {11 * u}" fill="none" stroke="COL" stroke-width="{1.5 * u}"/>'
    defs = f'<filter id="b" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="{.55 * u}"/></filter>'
    return svg(s, f'<g opacity="{.85 * o}" filter="url(#b)">{shape.replace("COL", "#000")}</g><g opacity="{o if on else .75}">{shape.replace("COL", "#fff")}</g>', defs)


def render(s, text):
    png = subprocess.run(["rsvg-convert", "-w", str(s), "-h", str(s)], input=text.encode(), capture_output=True, check=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGBA")


def dib(im):
    """32-bit bitmap with its mask, as icons up to 64 pixels are stored"""
    w, h = im.size
    px = im.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
    row = ((w + 31) // 32) * 4
    mask = bytearray()
    a = im.getchannel("A").transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes()
    for y in range(h):
        r = bytearray(row)
        for x in range(w):
            if a[y * w + x] == 0:
                r[x // 8] |= 0x80 >> (x % 8)
        mask += r
    return struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, len(px) + len(mask), 0, 0, 0, 0) + px + bytes(mask)


def ico(name, draw, on, sizes):
    parts = []
    for s in sizes:
        im = render(s, draw(s, on))
        if s >= 128:
            f = io.BytesIO()
            im.save(f, "PNG", optimize=True)
            parts.append(f.getvalue())
        else:
            parts.append(dib(im))
    head, off = struct.pack("<HHH", 0, 1, len(sizes)), 6 + 16 * len(sizes)
    for s, p in zip(sizes, parts):
        head += struct.pack("<BBBBHHII", s & 255, s & 255, 0, 0, 1, 32, len(p), off)
        off += len(p)
    (OUT / name).write_bytes(head + b"".join(parts))
    print(name, off, "bytes")


if __name__ == "__main__":
    APP, SMALL = [256, 48, 40, 32, 24, 20, 16], [32, 24, 20, 16]
    for style, draw in (("aero", aero), ("flat", flat)):
        ico(f"app-{style}.ico", draw, True, APP)
        ico(f"off-{style}.ico", draw, False, [48, 40, 32, 24, 20, 16])
    ico("tray-on.ico", tray, True, SMALL)
    ico("tray-off.ico", tray, False, SMALL)
