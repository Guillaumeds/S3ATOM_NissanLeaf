#!/usr/bin/env python3
"""Decode a Leaf Logger file (L0000123.BIN from the SD card, or downloaded from leaf.briefbudget.com).

Format: firmware/leaf_logfmt.h.  Usage:
  python3 tools/leaflog.py FILE              one line per record
  python3 tools/leaflog.py FILE --candump    candump -L style lines (for SavvyCAN, cantools, can-utils)
  python3 tools/leaflog.py FILE --summary
"""
import struct
import sys

GPS = struct.Struct('<iiiHHBBBB')


def decode(buf):
    """Yields dicts: header, then records. Stops quietly at a cut-off record (power loss)."""
    if len(buf) < 32 or buf[:8] != b'LEAFLOG1':
        raise ValueError('not a Leaf Logger file')
    file_id, start_ms, start_unix, boot_id = struct.unpack_from('<IIII', buf, 8)
    yield {'type': 'header', 'file_id': file_id, 'start_ms': start_ms, 'start_unix': start_unix, 'boot_id': boot_id}
    p, n, t = 32, len(buf), start_ms
    ids, dlcs, prev = [], [], []
    clock = (start_unix, start_ms) if start_unix else None
    try:
        while p < n:
            h = buf[p]
            p += 1
            if h < 0xF0:
                if h >= len(ids):
                    raise ValueError(f'unknown table entry {h} at byte {p - 1}')
                mask = buf[p]
                p += 1
                d = prev[h]
                for i in range(dlcs[h]):
                    if mask & (1 << i):
                        if p >= n:
                            raise IndexError
                        d[i] = buf[p]
                        p += 1
                ident = ids[h]
                rec = {'type': 'can', 'ms': t, 'id': ident & 0x1FFFFFFF, 'ext': bool(ident >> 31), 'data': bytes(d[:dlcs[h]])}
                if clock:
                    rec['unix'] = clock[0] + (t - clock[1]) / 1000.0
                yield rec
            elif h == 0xF0:
                t = (t + 1) & 0xFFFFFFFF
            elif h == 0xF1:
                t = (t + buf[p]) & 0xFFFFFFFF
                p += 1
            elif h == 0xF2:
                (t,) = struct.unpack_from('<I', buf, p)
                p += 4
            elif h == 0xF3:
                ident, dlc = struct.unpack_from('<IB', buf, p)
                p += 5
                ids.append(ident)
                dlcs.append(min(dlc, 8))
                prev.append(bytearray(8))
            elif h == 0xF4:
                ln = buf[p]
                body = buf[p + 1:p + 1 + ln]
                if len(body) < ln:
                    raise IndexError
                p += 1 + ln
                lat, lon, alt, spd, crs, sats, fix, hdop, snr = GPS.unpack_from(body)
                yield {'type': 'gps', 'ms': t, 'lat': lat / 1e7, 'lon': lon / 1e7, 'alt_m': alt / 100, 'speed_kmh': spd * 0.036,
                       'course': crs / 100, 'sats': sats, 'fix': fix, 'hdop': None if hdop == 255 else hdop / 10, 'snr': snr}
            elif h == 0xF5:
                u, m = struct.unpack_from('<II', buf, p)
                p += 8
                clock = (u, m)
                yield {'type': 'clock', 'ms': t, 'unix': u, 'at_ms': m}
            elif h == 0xF6:
                (lost,) = struct.unpack_from('<I', buf, p)
                p += 4
                yield {'type': 'lost', 'ms': t, 'lost': lost}
            else:
                raise ValueError(f'unknown record 0x{h:02X} at byte {p - 1}')
    except (IndexError, struct.error):
        yield {'type': 'truncated', 'at': p}


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    buf = open(sys.argv[1], 'rb').read()
    mode = sys.argv[2] if len(sys.argv) > 2 else ''
    if mode == '--summary':
        c = {}
        ids = set()
        t0 = t1 = None
        for r in decode(buf):
            c[r['type']] = c.get(r['type'], 0) + 1
            if r['type'] == 'can':
                ids.add(r['id'])
                t0 = r['ms'] if t0 is None else t0
                t1 = r['ms']
        print(c, f'{len(ids)} IDs', f'{(t1 - t0) / 1000:.1f} s' if t0 is not None else '')
        return
    for r in decode(buf):
        if mode == '--candump':
            if r['type'] == 'can':
                ts = r.get('unix', r['ms'] / 1000)
                fmt = '%08X' if r['ext'] else '%03X'
                print(f'({ts:.3f}) can0 {fmt % r["id"]}#{r["data"].hex().upper()}')
        else:
            print(r)


if __name__ == '__main__':
    main()
