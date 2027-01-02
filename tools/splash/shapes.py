#!/usr/bin/env python3
"""shapes.py OUT.json : the sticker's leaf and lettering as polygons for scene.html (y up, leaf about 2.4 units tall)."""
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from gen_screen_art import leaf, word  # noqa: E402


def rings(g, k, cx, cy):
    g = g.simplify(0.02)
    return [[[[round((x - cx) * k, 4), round((cy - y) * k, 4)] for x, y in r.coords[:-1]] for r in [p.exterior, *p.interiors]]
            for p in ([g] if g.geom_type == 'Polygon' else g.geoms)]


cut, whole = leaf(100)
w = word('Serendipity', 268)
b = w.bounds
at = (4.0 / 268, (b[0] + b[2]) / 2, (b[1] + b[3]) / 2)
json.dump({'leaf': rings(cut, 0.026, 48, 53), 'leaf_whole': rings(whole.buffer(-2.5), 0.026, 48, 53),
           'word': rings(w, *at), 'word_fat': rings(w.buffer(3.2), *at)}, open(sys.argv[1], 'w'))
