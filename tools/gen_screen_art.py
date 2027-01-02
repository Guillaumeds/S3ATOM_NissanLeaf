#!/usr/bin/env python3
"""Draws the logger screen's lettering and the Serendipity logo into firmware/leaf_art.h (4-bit alpha, no colours).

  apt-get install fonts-urw-base35 fonts-inter ; pip install pillow shapely fonttools
  python3 tools/gen_screen_art.py

The leaf and the word "Serendipity" are the same shapes as the sticker on the logger's box (Dec 2026): the leaf
outline below, and the URW Z003 script, slightly thickened. Only needed again if a letter, size or shape changes.
"""
import math
import os

from fontTools.pens.basePen import BasePen
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFilter
from shapely import affinity
from shapely.geometry import LineString, Polygon
from shapely.ops import unary_union

INTER = '/usr/share/fonts/opentype/inter/'
SCRIPT = '/usr/share/fonts/opentype/urw-base35/Z003-MediumItalic.otf'
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'firmware', 'leaf_art.h')
SS = 6  # supersampling

DIGITS = '0123456789.-+~'
ASCII = ''.join(chr(c) for c in range(32, 127)) + '·°–'
#        name      font file                     px  characters  thicken  equal-width digits
FONTS = [('HUGE', INTER + 'InterDisplay-SemiBold.otf', 82, DIGITS, 0, True),
         ('BIG', INTER + 'InterDisplay-SemiBold.otf', 46, DIGITS, 0, True),
         ('MID', INTER + 'Inter-SemiBold.otf', 23, ASCII, 0, True),
         ('TXT', INTER + 'Inter-Medium.otf', 17, ASCII, 0, False),
         ('SCRIPT', SCRIPT, 34, ''.join(c for c in ASCII if c.isalpha() or c == ' '), 0.35, False)]


class Flat(BasePen):
    """Glyph outlines as point lists."""
    def __init__(self, gs, steps=8):
        super().__init__(gs)
        self.contours, self.cur, self.steps = [], [], steps

    def _moveTo(self, p): self.cur = [p]
    def _lineTo(self, p): self.cur.append(p)

    def _curveToOne(self, a, b, c):
        p = self.cur[-1]
        for i in range(1, self.steps + 1):
            t = i / self.steps
            m = 1 - t
            self.cur.append(tuple(m**3 * p[k] + 3 * m * m * t * a[k] + 3 * m * t * t * b[k] + t**3 * c[k] for k in (0, 1)))

    def _closePath(self):
        if len(self.cur) > 2:
            self.contours.append(self.cur)
        self.cur = []
    _endPath = _closePath


class Face:
    def __init__(self, path, px):
        f = TTFont(path)
        self.gs, self.cmap, self.hmtx = f.getGlyphSet(), f.getBestCmap(), f['hmtx']
        self.s = px / f['head'].unitsPerEm

    def glyph(self, ch):
        """(shape in px with y down and the baseline at 0, advance)"""
        n = self.cmap[ord(ch)]
        pen = Flat(self.gs)
        self.gs[n].draw(pen)
        g = None
        for c in pen.contours:
            p = Polygon([(x * self.s, -y * self.s) for x, y in c]).buffer(0)
            g = p if g is None else g.symmetric_difference(p)
        return g, self.hmtx[n][0] * self.s


def raster(g, x0, y0, w, h):
    """shape -> w x h alpha image"""
    im = Image.new('L', (w * SS, h * SS), 0)
    d = ImageDraw.Draw(im)
    for p in [g] if g.geom_type == 'Polygon' else list(g.geoms):
        d.polygon([((x - x0) * SS, (y - y0) * SS) for x, y in p.exterior.coords], fill=255)
        for r in p.interiors:
            d.polygon([((x - x0) * SS, (y - y0) * SS) for x, y in r.coords], fill=0)
    return im.resize((w, h), Image.BOX)


def pack(im):
    """4 bits per pixel, high half first, rows start on a byte"""
    w, h = im.size
    px = im.load()
    out = bytearray()
    for y in range(h):
        row = [(px[x, y] * 15 + 127) // 255 for x in range(w)] + [0] * (w & 1)
        out += bytes(row[i] << 4 | row[i + 1] for i in range(0, len(row), 2))
    return bytes(out)


def leaf(size):
    """The sticker's leaf: (shape with the veins cut out, shape without the cut)"""
    def cubic(p0, p1, p2, p3, n=24):
        return [tuple((1-t)**3*p0[k]+3*(1-t)**2*t*p1[k]+3*(1-t)*t**2*p2[k]+t**3*p3[k] for k in (0, 1)) for t in [i/n for i in range(n+1)]]
    body = Polygon(cubic((12, 88), (8, 50), (35, 14), (90, 10)) + cubic((90, 10), (88, 60), (55, 90), (12, 88))[1:])
    stem = LineString([(12, 88), (3, 97)]).buffer(2.6)
    rib = [((1-t)**2*16+2*(1-t)*t*46+t**2*84, (1-t)**2*84+2*(1-t)*t*56+t**2*16) for t in [i/20 for i in range(21)]]
    veins = [LineString(rib)] + [LineString(s) for s in [[(31, 69), (25, 50)], [(45, 55), (41, 34)], [(59, 41), (57, 23)],
                                                         [(31, 69), (49, 75)], [(45, 55), (66, 60)], [(59, 41), (77, 44)]]]
    whole = unary_union([body, stem])
    cut = whole.difference(unary_union([v.buffer(0.7 * 100 / 15 / 2) for v in veins]))
    return [affinity.scale(g, size / 100, size / 100, origin=(0, 0)) for g in (cut, whole)]


def word(text, width):
    def build(px):
        f, x, parts = Face(SCRIPT, px), 0, []
        for ch in text:
            g, adv = f.glyph(ch)
            parts.append(affinity.translate(g, x, 0))
            x += adv
        return unary_union(parts).buffer(px * 0.027, join_style=1)
    b = build(100).bounds
    return build(100 * width / (b[2] - b[0]))


def main():
    blob, glyphs, fonts, images = bytearray(), [], [], []
    for name, path, px, chars, thick, equal in FONTS:
        f = Face(path, px)
        first = len(glyphs)
        dw = max(f.glyph(c)[1] for c in '0123456789')
        for ch in sorted(set(chars)):
            g, adv = f.glyph(ch)
            shift = 0
            if equal and ch.isdigit():
                shift, adv = (dw - adv) / 2, dw
            if g is None or g.is_empty:
                glyphs.append((ord(ch), round(adv), 0, 0, 0, 0, len(blob)))
                continue
            g = affinity.translate(g.buffer(thick) if thick else g, shift, 0)
            b = g.bounds
            x0, y0 = math.floor(b[0]), math.floor(b[1])
            w, h = math.ceil(b[2]) - x0, math.ceil(b[3]) - y0
            glyphs.append((ord(ch), round(adv), x0, y0, w, h, len(blob)))
            blob += pack(raster(g, x0, y0, w, h))
        fonts.append((name, first, len(glyphs) - first, px))

    def image(name, core, glow_of, pad, blur, gain):
        b = unary_union([core, glow_of]).bounds
        x0, y0 = math.floor(b[0]) - pad, math.floor(b[1]) - pad
        w, h = math.ceil(b[2]) + pad - x0, math.ceil(b[3]) + pad - y0
        c = raster(core, x0, y0, w, h)
        gl = raster(glow_of.buffer(1.5), x0, y0, w, h).filter(ImageFilter.GaussianBlur(blur)).point(lambda v: min(255, int(v * gain)))
        a = len(blob)
        blob.extend(pack(c))
        g = len(blob)
        blob.extend(pack(gl))
        images.append((name, w, h, a, g))

    cut, whole = leaf(118)
    image('LEAF', cut, whole, 14, 5, 1.15)
    s = word('Serendipity', 268)
    image('WORD', s, s, 12, 4, 1.25)
    cut, whole = leaf(24)
    image('MINI', whole, whole, 4, 2, 0.8)

    with open(OUT, 'w') as o:
        o.write('// Generated by tools/gen_screen_art.py: lettering and logo for the screen. Do not edit by hand.\n'
                '// Lettering: Inter (SIL OFL 1.1) and URW Z003 (AGPL 3 with font exception), drawn as pictures.\n'
                '#pragma once\n#include <cstdint>\n\nnamespace leaf_art {\n\n'
                'struct Glyph { uint16_t code; uint8_t adv; int8_t x, y; uint8_t w, h; uint32_t at; };  // y from the baseline\n'
                'struct Font { const Glyph *g; uint16_t n; uint8_t px; };\n'
                'struct Image { uint16_t w, h; uint32_t core, glow; };  // both at 4 bits per pixel in DATA\n\n')
        o.write('static const Glyph GLYPHS[] = {\n')
        for i in range(0, len(glyphs), 5):
            o.write('    ' + ' '.join('{%d,%d,%d,%d,%d,%d,%d},' % g for g in glyphs[i:i + 5]) + '\n')
        o.write('};\n')
        for name, first, n, px in fonts:
            o.write(f'static const Font {name} = {{GLYPHS + {first}, {n}, {px}}};\n')
        for name, w, h, a, g in images:
            o.write(f'static const Image {name} = {{{w}, {h}, {a}, {g}}};\n')
        o.write(f'\n// {len(blob)} bytes\nstatic const uint8_t DATA[] = {{\n')
        for i in range(0, len(blob), 40):
            o.write(','.join(str(b) for b in blob[i:i + 40]) + ',\n')
        o.write('};\n\n}  // namespace leaf_art\n')
    print(OUT, len(glyphs), 'glyphs,', len(blob), 'bytes', [(n, w, h) for n, w, h, *_ in images])


if __name__ == "__main__":
    main()
