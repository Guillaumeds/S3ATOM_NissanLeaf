#!/usr/bin/env python3
"""pack.py FRAMES_DIR SUBFRAMES FPS OUT.bin : averages the subframes (motion blur), shrinks to the screen, and packs.

Format, little-endian: "FLM1", u16 frames, u16 frames per second, u32 offsets[frames + 1] from the file start, JPEGs
(baseline, 4:2:0: what the decoder in the ESP32-S3's ROM reads).
"""
import glob
import io
import struct
import sys

import numpy as np
from PIL import Image

src, sub, fps, out = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
files = sorted(glob.glob(src + '/f*.jpg'))
jpgs = []
for i in range(0, len(files), sub):
    a = np.mean([np.asarray(Image.open(f).convert('RGB'), np.float32) ** 2.2 for f in files[i:i + sub]], axis=0) ** (1 / 2.2)
    left = (len(files) - i) / sub / fps
    a *= min(1, left / 0.35)                       # fades to the first screen
    im = Image.fromarray(np.clip(a + 0.5, 0, 255).astype(np.uint8)).resize((320, 240), Image.LANCZOS)
    b = io.BytesIO()
    im.save(b, 'JPEG', quality=74, subsampling='4:2:0', optimize=False, progressive=False)
    jpgs.append(b.getvalue())
at, offs = 8 + 4 * (len(jpgs) + 1), []
for j in jpgs:
    offs.append(at)
    at += len(j)
offs.append(at)
open(out, 'wb').write(b'FLM1' + struct.pack('<HH', len(jpgs), fps) + struct.pack(f'<{len(offs)}I', *offs) + b''.join(jpgs))
print(len(jpgs), 'frames', at, 'bytes, largest', max(map(len, jpgs)))
