#!/usr/bin/env python3
"""Leaf diagnostics from a logger file: warning / lamp signals over time, tyre pressures, and any fault codes
(DTCs) that control units sent back. Uses the database in data/leaf/ (see data/leaf/README.md).

  python3 tools/leafdiag.py LOG.BIN [LOG2.BIN ...]        report
  python3 tools/leafdiag.py --dtc C1704                   look up a code
  python3 tools/leafdiag.py --ecus                        list control units and their diagnostic IDs

Log files: from the SD card (L0000123.BIN) or https://leaf.briefbudget.com/api/logs/<id> (format: leaflog.py).
"""
import glob
import json
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from leaflog import decode  # noqa: E402

DATA = os.path.join(ROOT, 'data', 'leaf')


def load():
    ecus = json.load(open(os.path.join(DATA, 'ecus.json')))
    bc = json.load(open(os.path.join(DATA, 'broadcast.json')))
    dtc = {c['code']: c for c in json.load(open(os.path.join(DATA, 'dtc.json')))['codes']}
    # optional local-only dictionary (tools/fetch_leaf_sources.sh): Nissan service-manual titles from canair
    for y in glob.glob(os.path.join(DATA, 'local', 'canair', 'profiles', 'nissan-leaf-ze1-ev', 'ecus', '*.yaml')):
        ecu = os.path.basename(y)[:-5].upper()
        code = None
        for line in open(y, encoding='utf-8'):
            m = re.match(r'^    ([BCPU][0-9A-F]{4}):\s*$', line)
            if m:
                code = m.group(1)
                continue
            m = re.match(r'^      description:\s*(.+)$', line)
            if m and code and code not in dtc:
                dtc[code] = {'code': code, 'ecu': ecu, 'meaning': m.group(1).strip().strip('"'),
                             'source': 'local: canair ZE1 service-manual title (not redistributed)'}
                code = None
    return ecus, bc, dtc


def sig_value(data, s):
    """Raw DBC signal value from frame bytes."""
    n = len(data)
    if s['byte_order'] == 'intel':
        v = int.from_bytes(data, 'little')
        raw = (v >> s['start']) & ((1 << s['len']) - 1)
    else:  # motorola: start = MSB, sawtooth numbering
        bits = []
        pos = s['start']
        for _ in range(s['len']):
            byte, bit = divmod(pos, 8)
            if byte >= n:
                return None
            bits.append((data[byte] >> bit) & 1)
            if bit == 0:
                pos = (byte + 1) * 8 + 7
            else:
                pos -= 1
        raw = 0
        for b in bits:
            raw = (raw << 1) | b
    if s['signed'] and raw >> (s['len'] - 1):
        raw -= 1 << s['len']
    return raw * s['scale'] + s['offset']


def dtc_name(b1, b2):
    letter = 'PCBU'[b1 >> 6]
    return '%s%d%X%02X' % (letter, (b1 >> 4) & 3, b1 & 0xF, b2)


def ts(r):
    u = r.get('unix')
    return time.strftime('%Y-%m-%d %H:%M:%S', time.gmtime(u)) if u else 't+%.1fs' % (r['ms'] / 1000)


def report(files, ecus, bc, dtc):
    warn = {int(e['id'], 16): e for e in bc['car_can'] if e['warning']}
    rsp = {int(e['rsp'], 16): e['name'] for e in ecus['ecus'] if e.get('rsp')}
    req = {int(e['req'], 16): e['name'] for e in ecus['ecus'] if e.get('req')}
    lamp_sigs = {fid: [s for s in e['signals'] if re.search(r'lamp|light|warn|malf|dtc|fail', s['name'], re.I)]
                 for fid, e in warn.items()}
    last_sig, last_385, isotp = {}, None, {}
    changes = {}
    events = []
    for fn in files:
        buf = open(fn, 'rb').read()
        for r in decode(buf):
            if r['type'] != 'can':
                continue
            fid, d = r['id'], r['data']
            if fid == 0x385 and len(d) >= 6:
                cur = (d[0], d[1], tuple(x * 0.25 for x in d[2:6]))
                if last_385 is None or cur[:2] != last_385[:2] or \
                        max(abs(a - b) for a, b in zip(cur[2], last_385[2])) >= 1.0:
                    flags = 'flags b0=%02X b1=%02X' % (d[0], d[1])
                    if d[0] & 0x10 or d[1] & 0x04:
                        flags += '  ** TPMS WARNING FLAGS SET (seen with a low tyre, 17 Dec 2026) **'
                    events.append((ts(r), 'TPMS', 'psi b2..b5 = %s  %s  (b3 = front left on this car)' %
                                   (' / '.join('%.2f' % p for p in cur[2]), flags)))
                    last_385 = cur
            if fid in lamp_sigs:
                for s in lamp_sigs[fid]:
                    v = sig_value(d, s)
                    k = (fid, s['name'])
                    if v is not None and last_sig.get(k) != v:
                        if k in last_sig:
                            changes[k] = changes.get(k, 0) + 1
                            if changes[k] <= 20:
                                events.append((ts(r), '0x%03X' % fid, '%s %s -> %s' % (s['name'], last_sig[k], v)))
                        else:
                            events.append((ts(r), '0x%03X' % fid, '%s = %s (first)' % (s['name'], v)))
                        last_sig[k] = v
            if fid in req and d[0] >> 4 != 3 and not (len(d) > 1 and d[1] in (0x21, 0x22)):  # skip data reads, flow control
                events.append((ts(r), 'request', '%s <- %s' % (req[fid], d.hex(' '))))
            if fid in rsp:
                pci = d[0] >> 4
                if pci == 0:
                    msg = bytes(d[1:1 + (d[0] & 15)])
                elif pci == 1:
                    isotp[fid] = [((d[0] & 15) << 8) | d[1], bytearray(d[2:])]
                    continue
                elif pci == 2 and fid in isotp:
                    isotp[fid][1] += d[1:]
                    if len(isotp[fid][1]) < isotp[fid][0]:
                        continue
                    n, b = isotp.pop(fid)
                    msg = bytes(b[:n])
                else:
                    continue
                name = rsp[fid]
                if msg[:1] == b'\x59' and len(msg) >= 3:      # UDS 19 02 answer
                    codes = [(msg[i], msg[i + 1], msg[i + 3]) for i in range(3, len(msg) - 3, 4)]
                    for b1, b2, st in codes:
                        c = dtc_name(b1, b2)
                        events.append((ts(r), 'DTC', '%s %s status %02X: %s' %
                                       (name, c, st, dtc.get(c, {}).get('meaning', 'unknown code'))))
                    if not codes:
                        events.append((ts(r), 'DTC', '%s: no fault codes' % name))
                elif msg[:1] == b'\x58' and len(msg) >= 2:    # KWP 18 answer
                    for i in range(2, len(msg) - 2, 3):
                        c = dtc_name(msg[i], msg[i + 1])
                        events.append((ts(r), 'DTC', '%s %s status %02X: %s' %
                                       (name, c, msg[i + 2], dtc.get(c, {}).get('meaning', 'unknown code'))))
                    if msg[1] == 0:
                        events.append((ts(r), 'DTC', '%s: no fault codes' % name))
                elif msg[:1] == b'\x7f' and len(msg) >= 3:
                    if msg[2] != 0x78:
                        events.append((ts(r), 'answer', '%s refused service %02X (NRC %02X)' % (name, msg[1], msg[2])))
    noisy = [k for k, n in changes.items() if n > 20]
    for t, kind, text in events:
        print(t, kind.ljust(8), text)
    if noisy:
        print('\n(more than 20 changes, not all shown: %s)' % ', '.join('0x%03X %s' % k for k in noisy))
    if not events:
        print('no warning-related frames found')


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    ecus, bc, dtc = load()
    if sys.argv[1] == '--dtc':
        for c in sys.argv[2:]:
            e = dtc.get(c.upper())
            print(c.upper(), '->', json.dumps(e) if e else 'not in database (run tools/fetch_leaf_sources.sh for more)')
        return
    if sys.argv[1] == '--ecus':
        for e in ecus['ecus']:
            print('%-9s req %-5s rsp %-5s %-12s %s' % (e['name'], e['req'], e['rsp'], e['status'][:12], e['desc']))
        return
    report(sys.argv[1:], ecus, bc, dtc)


if __name__ == '__main__':
    try:
        main()
    except BrokenPipeError:
        pass
