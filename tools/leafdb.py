#!/usr/bin/env python3
"""Turns logger files into the readings database (D1 "leaf-logger" behind leaf.briefbudget.com) and documents it.

  python3 tools/leafdb.py seed                 SQL that (re)fills the dictionary tables (meta_*, ref_*)
  python3 tools/leafdb.py decode FILE [...]    SQL for the minutes/faults of logger files (prints to stdout)
        [--device leaf-logger] [--log-id N] [--offset UNIX_MINUS_MS_S]
  python3 tools/leafdb.py show FILE            readings of one file, as text (no database)
  python3 tools/leafdb.py sync [--max N] [--redo]   decode every uploaded file not yet in D1 (needs wrangler +
                                               token; uses worker/wrangler.toml). --redo: start again from the
                                               first file (after a decoder fix)
  python3 tools/leafdb.py docs                 rewrite docs/reference/leaf-database.md

What becomes a reading (a "key"):
  this_car   decodes checked on this car (data/leaf/this_car.json), e.g. tyre_fl_psi, climate_kw
  broadcast  every named signal of the open Leaf database (data/leaf/broadcast.json), e.g. SteeringAngle
  diag       fields of the answers to the logger's diagnostic requests (this_car.json "diag"), e.g. cell_17_v
  gps        the logger's GPS
Every key is listed with its meaning in table ref_keys. Raw frames stay in R2 (bucket leaf-logs) for re-decoding.
"""
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from leaflog import decode as decode_file  # noqa: E402
from leafdiag import sig_value, dtc_name  # noqa: E402

DATA = os.path.join(ROOT, 'data', 'leaf')
SITE = 'https://leaf.briefbudget.com'
DB = 'leaf-logger'

# ---------------------------------------------------------------- the data dictionary (D1 meta_* + the docs)
TABLES = [
    ('minutes', 'One row per minute the car was on (driving or charging). Everything decoded in that minute: '
                'readings, every CAN ID seen, every diagnostic answer. Query the readings / readings_explained '
                'views for one row per reading.', [
        ('device', 'TEXT', None, 'Logger name (leaf-logger)'),
        ('minute', 'INTEGER', 'unix s', 'UTC time at the start of the minute'),
        ('readings', 'TEXT', None, 'JSON {key: [avg, min, max, last, samples]}; keys are explained in ref_keys'),
        ('frames', 'TEXT', None, 'JSON {"0x385": [frames, distinct payloads, last payload hex]}: every CAN ID '
                                 'seen that minute, including ones nobody has decoded yet'),
        ('answers', 'TEXT', None, 'JSON {"LBC 21 01": [answers, last answer hex]}: diagnostic answers, keyed by '
                                  'unit and the request bytes. 7F xx yy = refused (yy is the reason code)'),
    ]),
    ('readings', 'View: minutes.readings as one row per minute per key.', [
        ('device', 'TEXT', None, 'Logger name'),
        ('minute', 'INTEGER', 'unix s', 'UTC time at the start of the minute'),
        ('key', 'TEXT', None, 'What was measured (ref_keys.key)'),
        ('avg', 'REAL', 'see ref_keys.unit', 'Average over the minute'),
        ('min', 'REAL', 'see ref_keys.unit', 'Lowest value in the minute'),
        ('max', 'REAL', 'see ref_keys.unit', 'Highest value in the minute'),
        ('last', 'REAL', 'see ref_keys.unit', 'Last value in the minute'),
        ('samples', 'INTEGER', None, 'How many values the minute had'),
    ]),
    ('readings_explained', 'View: readings joined with ref_keys (unit, about, status, kind, origin).', []),
    ('diag_inventory', 'View: every diagnostic request that got an answer, how often, first/last minute, a sample.', [
        ('request', 'TEXT', None, 'Unit and request bytes, e.g. "VCM 22 12 03"'),
        ('minutes_seen', 'INTEGER', None, 'Minutes with at least one answer'),
        ('first_minute', 'INTEGER', 'unix s', 'First minute it answered'),
        ('last_minute', 'INTEGER', 'unix s', 'Last minute it answered'),
        ('sample', 'TEXT', None, 'An answer (hex)'),
    ]),
    ('faults', 'Fault codes (DTCs) control units reported to the logger\'s read-only fault-code requests.', [
        ('device', 'TEXT', None, 'Logger name'),
        ('unit', 'TEXT', None, 'Control unit (ref_units.name)'),
        ('code', 'TEXT', None, 'Fault code, e.g. C1704; meaning in ref_dtc'),
        ('detail', 'TEXT', None, 'Bytes after the code, hex: failure type and status (UDS), or status (KWP)'),
        ('first_ts', 'INTEGER', 'unix s', 'First time it was reported'),
        ('last_ts', 'INTEGER', 'unix s', 'Last time it was reported'),
        ('reads', 'INTEGER', None, 'How many fault-code reads included it'),
    ]),
    ('decoded_logs', 'Which uploaded log files (table logs) are in minutes/faults.', [
        ('log_id', 'INTEGER', None, 'logs.id'),
        ('ts', 'INTEGER', 'unix s', 'When it was decoded'),
        ('minutes', 'INTEGER', None, 'Minutes it added to'),
        ('frames', 'INTEGER', None, 'CAN frames in it'),
        ('note', 'TEXT', None, 'Why it was skipped, if it was (e.g. no clock)'),
    ]),
    ('ref_keys', 'Dictionary: every reading key, where it comes from and what it means.', [
        ('key', 'TEXT', None, 'Reading name used in minutes.readings'),
        ('kind', 'TEXT', None, 'this_car (checked on this car) / broadcast (open database) / diag (asked for) / gps'),
        ('origin', 'TEXT', None, 'CAN ID (0x385), diagnostic request ("LBC 21 01") or gps'),
        ('layout', 'TEXT', None, 'Where the value sits: bytes/bits, byte order, mask'),
        ('scale', 'REAL', None, 'value = raw * scale + offset'),
        ('offset', 'REAL', None, 'value = raw * scale + offset'),
        ('unit', 'TEXT', None, 'Unit of the value'),
        ('about', 'TEXT', None, 'What it means'),
        ('status', 'TEXT', None, 'How sure we are (confirmed on this car / plausible / from the database only)'),
        ('source', 'TEXT', None, 'Where the decode comes from'),
    ]),
    ('ref_messages', 'Dictionary: broadcast CAN messages (data/leaf/broadcast.json).', [
        ('id', 'TEXT', None, 'CAN ID, e.g. 0x385'),
        ('name', 'TEXT', None, 'Name in the open database'),
        ('dlc', 'INTEGER', 'bytes', 'Length'),
        ('sender', 'TEXT', None, 'Unit that sends it'),
        ('about', 'TEXT', None, 'Comment'),
        ('seen', 'INTEGER', None, '1 = seen on this car'),
        ('warning', 'INTEGER', None, '1 = carries warning-lamp or fault state'),
        ('status', 'TEXT', None, 'How well it is decoded'),
        ('source', 'TEXT', None, 'Where the description comes from'),
    ]),
    ('ref_units', 'Dictionary: control units and their diagnostic CAN IDs (data/leaf/ecus.json).', [
        ('name', 'TEXT', None, 'Short name (VCM, LBC, BCM ...)'),
        ('req', 'TEXT', None, 'CAN ID the logger sends requests to'),
        ('rsp', 'TEXT', None, 'CAN ID the unit answers on'),
        ('about', 'TEXT', None, 'What the unit does'),
        ('protocol', 'TEXT', None, 'KWP2000 / UDS services it is known to answer'),
        ('known_reads', 'TEXT', None, 'JSON list of known requests'),
        ('safety', 'INTEGER', None, '1 = brakes/steering/airbag/speed: asked only while the car stands still'),
        ('status', 'TEXT', None, 'confirmed on this car / unconfirmed'),
        ('source', 'TEXT', None, 'Where the IDs come from'),
    ]),
    ('ref_dtc', 'Dictionary: fault codes we can explain (data/leaf/dtc.json).', [
        ('code', 'TEXT', None, 'Fault code'),
        ('ecu', 'TEXT', None, 'Unit that reports it'),
        ('system', 'TEXT', None, 'System'),
        ('meaning', 'TEXT', None, 'What it means'),
        ('light', 'TEXT', None, 'Which dash light comes on'),
        ('source', 'TEXT', None, 'Where it comes from'),
    ]),
    ('meta_tables', 'Dictionary: what each table is for (this list).', [
        ('name', 'TEXT', None, 'Table or view'), ('about', 'TEXT', None, 'What it holds')]),
    ('meta_columns', 'Dictionary: what each column means.', [
        ('table_name', 'TEXT', None, 'Table or view'), ('column_name', 'TEXT', None, 'Column'),
        ('type', 'TEXT', None, 'SQLite type'), ('unit', 'TEXT', None, 'Unit'), ('about', 'TEXT', None, 'Meaning')]),
    ('status', 'Status reports from the logger (every 30 s on Wi-Fi), JSON as sent. Kept 90 days. '
               'Reports from firmware 2026.12.18.64 and older: batt_kw x 0.730 is right, climate_kw reads double, '
               'kw is a dash gauge.', [
        ('id', 'INTEGER', None, 'Row id'), ('ts', 'INTEGER', 'unix s', 'Server time'),
        ('device', 'TEXT', None, 'Logger name'), ('fw', 'TEXT', None, 'Firmware version'),
        ('data', 'TEXT', None, 'The report (JSON): live values, battery poll, diag poller state per unit')]),
    ('logs', 'Uploaded SD-card log files (raw CAN + GPS); the files are in R2 bucket leaf-logs.', [
        ('id', 'INTEGER', None, 'Row id (GET /api/logs/<id> downloads it)'),
        ('ts', 'INTEGER', 'unix s', 'Upload time'), ('device', 'TEXT', None, 'Logger name'),
        ('seq', 'INTEGER', None, 'File number on the card'), ('file_id', 'INTEGER', None, 'Random, from the header'),
        ('boot_id', 'INTEGER', None, 'Random per logger power-on'), ('start_ms', 'INTEGER', 'ms', 'Logger clock at the first record'),
        ('start_unix', 'INTEGER', 'unix s', 'UTC at the first record (NULL = no clock yet)'),
        ('size', 'INTEGER', 'bytes', 'File size'), ('r2_key', 'TEXT', None, 'Object name in R2')]),
]

GPS_KEYS = [('gps_lat', 'deg', 'Latitude'), ('gps_lon', 'deg', 'Longitude'), ('gps_alt_m', 'm', 'Altitude'),
            ('gps_speed_kmh', 'km/h', 'Speed over ground'), ('gps_course', 'deg', 'Heading'),
            ('gps_sats', 'count', 'Satellites used'), ('gps_hdop', '', 'Horizontal dilution of precision (lower = better)')]

SLOPE_S = 5            # seconds of driving behind one slope_pct sample


# ---------------------------------------------------------------- the decoders
def load_refs():
    bc = json.load(open(os.path.join(DATA, 'broadcast.json')))
    car = json.load(open(os.path.join(DATA, 'this_car.json')))
    ecus = json.load(open(os.path.join(DATA, 'ecus.json')))
    dtc = json.load(open(os.path.join(DATA, 'dtc.json')))
    return bc, car, ecus, dtc


def _int(h):
    return int(h, 16) if isinstance(h, str) else h


def build_decoders(bc, car):
    """{can id: [(key, fn(data) -> value or None)]}, {"UNIT svc ident": [(key, fn)]}, [ref_keys rows]"""
    by_id, by_req, keys = {}, {}, []

    def this_car_fn(s):
        def f(d):
            w = s.get('when')
            if w and (w['byte'] >= len(d) or d[w['byte']] & w['mask'] != w['value']):
                return None
            if 'bits' in s:
                v = sig_value(d, {'byte_order': 'motorola', 'start': s['bits'][0], 'len': s['bits'][1],
                                  'signed': s.get('signed', False), 'scale': 1, 'offset': 0})
                if v is None:
                    return None
                v = int(v)
            else:
                b, n = s['byte'], s.get('len', 1)
                if b + n > len(d):
                    return None
                v = int.from_bytes(d[b:b + n], 'little' if s.get('le') else 'big', signed=s.get('signed', False))
            if v == s.get('none_if'):
                return None
            if 'mask' in s:
                v &= s['mask']
                if s.get('unit') == 'flag':
                    return 1 if v else 0
            if s.get('zero_is_none') and v == 0:
                return None
            return v * s.get('scale', 1) + s.get('offset', 0)
        return f

    for s in car['signals']:
        i = _int(s['id'])
        by_id.setdefault(i, []).append((s['key'], this_car_fn(s), s.get('times_rpm', False)))
        lay = (f"bits {s['bits'][0]}+{s['bits'][1]} (big-endian, DBC numbering)" if 'bits' in s else
               f"byte {s['byte']}" + (f"-{s['byte'] + s['len'] - 1}" if s.get('len', 1) > 1 else '')) + \
              (f", mask 0x{s['mask']:02X}" if 'mask' in s else '') + \
              (', low byte first' if s.get('le') else '') + (', signed' if s.get('signed') else '') + \
              (f", only when byte {s['when']['byte']} & 0x{s['when']['mask']:02X} = 0x{s['when']['value']:02X}" if 'when' in s else '') + \
              (' x 0x176 rpm x 2 pi / 60000' if s.get('times_rpm') else '')
        keys.append((s['key'], 'this_car', s['id'], lay, s.get('scale', 1), s.get('offset', 0), s.get('unit'),
                     s['desc'], s['status'], 'this car (data/leaf/this_car.json)'))

    for m in bc['car_can']:
        i = _int(m['id'])
        sel = next((s for s in m['signals'] if s.get('mux') == 'M'), None)
        for s in m['signals']:
            if s['name'].startswith('Unknown') or s.get('mux') == 'M' or s.get('wrong'):
                continue
            mux = int(s['mux'][1:]) if s.get('mux') else None

            def f(d, s=s, mux=mux, sel=sel):
                if s['byte_order'] == 'intel' and s['start'] + s['len'] > 8 * len(d):
                    return None
                if mux is not None and (sel is None or sig_value(d, sel) != mux):
                    return None
                return sig_value(d, s)
            by_id.setdefault(i, []).append((s['name'], f, False))
            lay = f"{s['byte_order']} start bit {s['start']}, {s['len']} bits" + (', signed' if s['signed'] else '') + \
                  (f", only when {sel['name']} = {mux}" if mux is not None and sel else '')
            keys.append((s['name'], 'broadcast', m['id'], lay, s['scale'], s['offset'], s.get('unit') or None,
                         ' '.join(x for x in [m.get('comment') and f"[{m['name']}]", s.get('comment')] if x) or m['name'],
                         s.get('check') or 'documented in the open AZE0 database, not yet confirmed on this car' + (', message seen' if m.get('seen_on_this_car') else ', message not seen'),
                         m.get('source', 'third_party/leaf_can_bus_messages')))

    for q in car['diag']:
        req = f"{q['unit']} {_int(q['service']):02X} {_int(q['ident']):02X}"
        for fd in q['fields']:
            n = fd.get('count', 1)
            stride = fd.get('stride', fd['len'])
            for k in range(n):
                key = fd['key'].replace('{i}', f'{k + 1:02d}' if n > 9 else str(k + 1))
                at = fd['at'] + k * stride

                def f(a, at=at, fd=fd):
                    if at + fd['len'] > len(a):
                        return None
                    raw = a[at:at + fd['len']]
                    if fd.get('none_if') is not None and int.from_bytes(raw, 'big') == fd['none_if']:
                        return None
                    v = int.from_bytes(raw, 'big', signed=fd.get('signed', False))
                    return v * fd.get('scale', 1) + fd.get('offset', 0)
                by_req.setdefault(req, []).append((key, f))
                keys.append((key, 'diag', req, f"answer bytes {at}-{at + fd['len'] - 1} (from the reply code), big-endian"
                             + (', signed' if fd.get('signed') else ''), fd.get('scale', 1), fd.get('offset', 0),
                             fd.get('unit'), fd['desc'] + (f' {k + 1}' if n > 1 else ''), fd['status'], 'this car + LeafSpy layout'))
    for k, u, a in GPS_KEYS:
        keys.append((k, 'gps', 'gps', 'logger GPS record', 1, 0, u, a, 'measured', 'logger'))
    keys.append(('slope_pct', 'this_car', '0x292', '0x292 bytes 0-1 (12 bits) and the change of 0x284 bytes 4-5', 1, 0, '%',
                 f'Slope of the road, + = uphill: (forward acceleration sensor - change of speed) / 9.81, over {SLOPE_S} s, only '
                 'above 5 km/h. The average of the minute is the useful figure',
                 'confirmed 2 Jan 2027: 0.92 against GPS climb over 500 m of road, minute averages 0.87, 0.4 % slope off', 'this car'))
    return by_id, by_req, keys


class Decoder:
    def __init__(self, refs=None):
        bc, car, ecus, _ = refs or load_refs()
        self.by_id, self.by_req, self.keys = build_decoders(bc, car)
        self.units_by_req = {_int(u['req']): u['name'] for u in ecus['ecus']}
        self.units_by_rsp = {_int(u['rsp']): u['name'] for u in ecus['ecus'] if u.get('rsp')}
        self.minutes = {}          # minute -> {'r': {key: [sum, min, max, last, n]}, 'f': {id: [n, set, last]}, 'a': {}}
        self.faults = {}           # (unit, code) -> [detail, first, last, reads]
        self.frames = 0
        self.rpm = (None, 0.0)     # motor rpm and when it was read, for readings that are torque x speed
        self.slope = None          # [start, speed then, last frame, sum of the sensor, samples] of the slope being measured
        self.speed = (None, 0.0)   # m/s and when it was read
        self.memo = {}
        self.last_req = {}         # unit -> request key
        self.isotp = {}            # rsp id -> [buffer, expected length, next sequence]

    def _m(self, t):
        mi = int(t // 60) * 60
        m = self.minutes.get(mi)
        if m is None:
            m = self.minutes[mi] = {'r': {}, 'f': {}, 'a': {}}
        return m

    @staticmethod
    def _add(r, key, v):
        a = r.get(key)
        if a is None:
            r[key] = [v, v, v, v, 1]
        else:
            a[0] += v
            if v < a[1]:
                a[1] = v
            if v > a[2]:
                a[2] = v
            a[3] = v
            a[4] += 1

    def frame(self, t, cid, data):
        self.frames += 1
        m = self._m(t)
        fk = '0x%03X' % cid
        fr = m['f'].get(fk)
        if fr is None:
            fr = m['f'][fk] = [0, set(), b'']
        fr[0] += 1
        if len(fr[1]) < 1000:
            fr[1].add(data)
        fr[2] = data
        decs = self.by_id.get(cid)
        if decs:
            mk = (cid, data)
            vals = self.memo.get(mk)
            if vals is None:
                vals = []
                for key, f, times_rpm in decs:
                    v = f(data)
                    if v is not None:
                        vals.append((key, v, times_rpm))
                if len(self.memo) > 200000:
                    self.memo.clear()
                self.memo[mk] = vals
            r = m['r']
            for key, v, times_rpm in vals:
                if key == 'motor_rpm':
                    self.rpm = (v, t)
                elif times_rpm:
                    rpm, at = self.rpm
                    if rpm is None or not 0 <= t - at < 0.5:
                        continue
                    v *= rpm * 2 * math.pi / 60000   # Nm x rpm -> kW
                self._add(r, key, v)
        if cid == 0x284 and len(data) >= 6:
            self.speed = ((data[4] << 8 | data[5]) / 360.0, t)
        elif cid == 0x292 and len(data) >= 2:
            self._slope(t, data[0] << 4 | data[1] >> 4)
        if 0x700 <= cid <= 0x7FF and data:
            if cid in self.units_by_req:
                pci = data[0]
                if pci >> 4 == 0 and 1 <= pci <= 7:
                    u = self.units_by_req[cid]
                    self.last_req[u] = f"{u} " + ' '.join('%02X' % b for b in data[1:1 + pci])
            if cid in self.units_by_rsp:
                self._isotp(t, cid, data)

    def _slope(self, t, raw):
        """The sensor (0.01 m/s2 a count, 2028 at rest) feels gravity as well as the car speeding up: what the speed
        doesn't explain is the slope."""
        v, at = self.speed
        if raw == 4095 or v is None or not 0 <= t - at < 0.5 or v < 5 / 3.6:
            self.slope = None
            return
        s = self.slope
        if s is None or not 0 <= t - s[2] < 1:
            self.slope = [t, v, t, 0.0, 0]
            return
        s[2] = t
        s[3] += (raw - 2028) * 0.01
        s[4] += 1
        if t - s[0] >= SLOPE_S:
            self._add(self._m(t)['r'], 'slope_pct', (s[3] / s[4] - (v - s[1]) / (t - s[0])) / 9.81 * 100)
            self.slope = [t, v, t, 0.0, 0]

    def _isotp(self, t, cid, d):
        pci = d[0] >> 4
        if pci == 0:
            n = d[0] & 0xF
            if 1 <= n <= 7:
                self._answer(t, self.units_by_rsp[cid], bytes(d[1:1 + n]))
            self.isotp.pop(cid, None)
        elif pci == 1 and len(d) >= 2:
            n = ((d[0] & 0xF) << 8) | d[1]
            self.isotp[cid] = [bytearray(d[2:]), n, 1]
        elif pci == 2:
            st = self.isotp.get(cid)
            if not st or (d[0] & 0xF) != st[2]:
                self.isotp.pop(cid, None)
                return
            st[0] += d[1:]
            st[2] = (st[2] + 1) & 0xF
            if len(st[0]) >= st[1]:
                self._answer(t, self.units_by_rsp[cid], bytes(st[0][:st[1]]))
                del self.isotp[cid]

    def _answer(self, t, unit, a):
        if a[0] == 0x7F and len(a) >= 3 and a[2] == 0x78:
            return  # "busy, answer follows"
        req = self.last_req.get(unit)
        # The logger sometimes asks the next question before a long answer (a fault-code list) is complete. Such an
        # answer belongs to the earlier question: never decode it as the new one. Data answers repeat the identifier.
        if req is not None and a[0] != 0x7F:
            p = bytes(int(x, 16) for x in req.split(' ', 1)[1].split())
            echo = {0x21: 2, 0x1A: 2, 0x22: 3}.get(p[0], 1)
            if a[0] != (p[0] + 0x40) & 0xFF or a[1:echo] != p[1:echo]:
                req = None
        if req is None:
            req = f"{unit} {(a[0] - 0x40) & 0xFF:02X}" + (f' {a[1]:02X}' if a[0] in (0x61, 0x5A) and len(a) > 1 else '')
        m = self._m(t)
        x = m['a'].get(req)
        if x is None:
            x = m['a'][req] = [0, '']
        x[0] += 1
        x[1] = a.hex().upper()
        decs = self.by_req.get(' '.join(req.split()[:3]))
        if decs and a[0] != 0x7F:
            for key, f in decs:
                v = f(a)
                if v is not None:
                    self._add(m['r'], key, v)
        recs = None
        if a[0] == 0x59 and len(a) >= 3:
            recs = [(a[i], a[i + 1], a[i + 2:i + 4]) for i in range(3, len(a) - 3, 4)]
        elif a[0] == 0x58 and len(a) >= 2:
            recs = [(a[i], a[i + 1], a[i + 2:i + 3]) for i in range(2, len(a) - 2, 3)]
        for b1, b2, det in recs or []:
            if b1 == 0 and b2 == 0:
                continue
            # UDS status byte: 0x01 failing now, 0x04 pending, 0x08 confirmed (stored). Codes with only
            # 0x10/0x40 ("not tested yet") are just ones the unit supports, not faults.
            if a[0] == 0x59 and not det[1] & 0x0D:
                continue
            k = (unit, dtc_name(b1, b2))
            f = self.faults.get(k)
            if f is None:
                self.faults[k] = [det.hex().upper(), t, t, 1]
            else:
                f[0], f[2], f[3] = det.hex().upper(), t, f[3] + 1

    def gps(self, t, r):
        if not r.get('fix'):
            return
        m = self._m(t)['r']
        for key, v in (('gps_lat', r['lat']), ('gps_lon', r['lon']), ('gps_alt_m', r['alt_m']),
                       ('gps_speed_kmh', r['speed_kmh']), ('gps_course', r['course']), ('gps_sats', r['sats']),
                       ('gps_hdop', r['hdop'])):
            if v is not None:
                self._add(m, key, v)

    def feed(self, buf, offset=None):
        """offset: unix seconds minus logger seconds for this power-on (from another file of the same boot);
        used until the file's own clock record. Returns (frames, records without a time)."""
        clock = offset
        untimed = 0
        for r in decode_file(buf):
            typ = r['type']
            if typ == 'clock':
                clock = r['unix'] - r['at_ms'] / 1000.0
                continue
            if typ not in ('can', 'gps'):
                continue
            t = r.get('unix')
            if t is None:
                if clock is None:
                    untimed += 1
                    continue
                t = clock + r['ms'] / 1000.0
            if typ == 'can':
                if not r['ext']:
                    self.frame(t, r['id'], r['data'])
            else:
                self.gps(t, r)
        return untimed

    def rows(self):
        def rnd(v):
            if isinstance(v, float):
                return float('%.6g' % v)
            return v
        for mi in sorted(self.minutes):
            m = self.minutes[mi]
            rd = {k: [rnd(a[0] / a[4]), rnd(a[1]), rnd(a[2]), rnd(a[3]), a[4]] for k, a in m['r'].items()}
            fr = {k: [a[0], len(a[1]), a[2].hex().upper()] for k, a in m['f'].items()}
            yield mi, rd, fr, m['a']


# ---------------------------------------------------------------- SQL
def q(v):
    if v is None:
        return 'NULL'
    if isinstance(v, bool):
        return '1' if v else '0'
    if isinstance(v, (int, float)):
        return repr(v)
    return "'" + str(v).replace("'", "''") + "'"


def js(o):
    return json.dumps(o, separators=(',', ':'), sort_keys=True)


def seed_sql():
    bc, car, ecus, dtc = load_refs()
    _, _, keys = build_decoders(bc, car)
    out = ['DELETE FROM meta_tables;', 'DELETE FROM meta_columns;', 'DELETE FROM ref_units;', 'DELETE FROM ref_messages;',
           'DELETE FROM ref_keys;', 'DELETE FROM ref_dtc;']
    for name, about, cols in TABLES:
        out.append(f'INSERT INTO meta_tables VALUES ({q(name)}, {q(about)});')
        for c in cols:
            out.append(f'INSERT INTO meta_columns VALUES ({q(name)}, {q(c[0])}, {q(c[1])}, {q(c[2])}, {q(c[3])});')
    safety = {'ABS', 'BRAKE', 'EPS', 'AIRBAG', 'VSP'}
    for u in ecus['ecus']:
        out.append('INSERT INTO ref_units VALUES (%s);' % ', '.join(q(x) for x in [
            u['name'], u['req'], u.get('rsp'), u.get('desc'), u.get('protocol'), js(u.get('known_reads', [])),
            1 if u['name'] in safety else 0, u.get('status'), ', '.join(u['source']) if isinstance(u.get('source'), list) else u.get('source')]))
    for m in bc['car_can']:
        out.append('INSERT INTO ref_messages VALUES (%s);' % ', '.join(q(x) for x in [
            m['id'], m['name'], m.get('dlc'), m.get('sender'), m.get('comment'), 1 if m.get('seen_on_this_car') else 0,
            1 if m.get('warning') else 0, m.get('status'), m.get('source')]))
    seen = set()
    for k in keys:
        if k[0] in seen:
            continue
        seen.add(k[0])
        out.append('INSERT INTO ref_keys VALUES (%s);' % ', '.join(q(x) for x in k))
    done = set()
    for c in dtc['codes']:
        if (c['code'], c['ecu']) in done:
            continue
        done.add((c['code'], c['ecu']))
        out.append('INSERT INTO ref_dtc VALUES (%s);' % ', '.join(q(c.get(x)) for x in
                                                                ['code', 'ecu', 'system', 'meaning', 'light', 'source']))
    return '\n'.join(out) + '\n'


def decode_sql(dec, device, log_id=None, note=None):
    out = []
    n = 0
    for mi, rd, fr, an in dec.rows():
        n += 1
        out.append('INSERT INTO minutes (device, minute, readings, frames, answers) VALUES (%s, %d, %s, %s, %s) '
                   'ON CONFLICT (device, minute) DO UPDATE SET readings = json_patch(minutes.readings, excluded.readings), '
                   'frames = json_patch(minutes.frames, excluded.frames), answers = json_patch(minutes.answers, excluded.answers);'
                   % (q(device), mi, q(js(rd)), q(js(fr)), q(js(an))))
    for (unit, code), (det, t0, t1, reads) in sorted(dec.faults.items()):
        out.append('INSERT INTO faults VALUES (%s, %s, %s, %s, %d, %d, %d) ON CONFLICT (device, unit, code) DO UPDATE SET '
                   'detail = excluded.detail, first_ts = MIN(faults.first_ts, excluded.first_ts), '
                   'last_ts = MAX(faults.last_ts, excluded.last_ts), reads = faults.reads + excluded.reads;'
                   % (q(device), q(unit), q(code), q(det), int(t0), int(t1), reads))
    if log_id is not None:
        out.append('INSERT OR REPLACE INTO decoded_logs VALUES (%d, %d, %d, %d, %s);' % (log_id, int(time.time()), n, dec.frames, q(note)))
    return out


# ---------------------------------------------------------------- D1 via wrangler
def wrangler(args, capture=True):
    cmd = ['npx', '--yes', 'wrangler@4'] + args
    r = subprocess.run(cmd, cwd=os.path.join(ROOT, 'worker'), capture_output=capture, text=True)
    if r.returncode:
        sys.stderr.write((r.stdout or '') + (r.stderr or ''))
        raise SystemExit(f'wrangler failed: {" ".join(args[:3])}')
    return r.stdout


def d1_query(sql):
    out = wrangler(['d1', 'execute', DB, '--remote', '--json', '--command', sql])
    res = json.loads(out[out.index('['):])
    return res[0]['results']


def d1_file(lines):
    with tempfile.NamedTemporaryFile('w', suffix='.sql', delete=False) as f:
        f.write('\n'.join(lines) + '\n')
        path = f.name
    try:
        wrangler(['d1', 'execute', DB, '--remote', '--file', path])
    finally:
        os.unlink(path)


def fetch_log(log_id, key):
    r = subprocess.run(['curl', '-sf', '--retry', '3', '-A', 'leaf-logger-decoder', f'{SITE}/api/logs/{log_id}'],
                       capture_output=True)
    if r.returncode == 0 and r.stdout[:8] == b'LEAFLOG1':
        return r.stdout
    with tempfile.TemporaryDirectory() as d:  # fall back to R2 directly
        p = os.path.join(d, 'f.bin')
        wrangler(['r2', 'object', 'get', f'leaf-logs/{key}', '--remote', '--file', p])
        return open(p, 'rb').read()


# Readings that were stored wrong or under a name no longer used (until 1 Jan 2027). --redo takes them out of every
# minute first: minutes merge key by key, so a key the decoder no longer gives would otherwise stay.
STALE_KEYS = ['batt_current_a', 'batt_current2_a', 'climate_kw', 'motor_kw', 'motor_rpm', 'soc_pct', 'gids', 'SteeringAngle',
              'LeadAcidBatteryVoltage', 'LB_Remain_Capacity', 'LB_New_Full_Capacity',
              'LB_Average_Battery_Temperature', 'BatteryPackTemperature']


def redo_sql():
    # the battery controller's readings too: a fault-code list was decoded as one of them now and then
    keys = sorted(set(STALE_KEYS) | {k[0] for k in Decoder().keys if k[1] == 'diag'})
    return ['UPDATE minutes SET readings = json_remove(readings, %s);' % ', '.join(q(f'$.{k}') for k in keys[i:i + 50])
            for i in range(0, len(keys), 50)] + ['DELETE FROM faults;', 'DELETE FROM decoded_logs;']


def sync(max_files, redo=False):
    if redo:  # decode every file again (after a decoder fix): minutes merge, faults are rebuilt
        d1_file(redo_sql())
    todo = d1_query('SELECT l.id, l.device, l.boot_id, l.ts, l.r2_key FROM logs l LEFT JOIN decoded_logs d ON d.log_id = l.id '
                    f'WHERE d.log_id IS NULL ORDER BY l.id LIMIT {int(max_files)}')
    if not todo:
        print('nothing to decode')
        return
    boots = {r['boot_id']: r['off'] for r in d1_query(
        'SELECT boot_id, MIN(start_unix - start_ms / 1000.0) AS off FROM logs WHERE start_unix IS NOT NULL GROUP BY boot_id')}
    refs = load_refs()
    batch, size = [], 0
    for r in todo:
        buf = fetch_log(r['id'], r['r2_key'])
        dec = Decoder(refs)
        untimed = dec.feed(buf, boots.get(r['boot_id']))
        note = None
        if untimed and not dec.minutes:
            if time.time() - r['ts'] < 2 * 86400:
                print(f"log {r['id']}: no clock yet, left for later")
                continue
            note = 'no clock: logger never learned the time during this power-on'
        elif untimed:
            note = f'{untimed} records before the clock was known were skipped'
        lines = decode_sql(dec, r['device'], r['id'], note)
        print(f"log {r['id']}: {dec.frames} frames, {len(dec.minutes)} minutes, {len(dec.faults)} fault codes" + (f' ({note})' if note else ''))
        batch += lines
        size += sum(len(x) for x in lines)
        if size > 2_000_000:
            d1_file(batch)
            batch, size = [], 0
    if batch:
        d1_file(batch)


# ---------------------------------------------------------------- docs
def docs():
    bc, car, ecus, dtc = load_refs()
    _, _, keys = build_decoders(bc, car)
    L = ['# Leaf readings database', '',
         '*Generated by `python3 tools/leafdb.py docs` from the dictionary in `tools/leafdb.py`; the same text is in the',
         'database itself, in tables `meta_tables` and `meta_columns` (SQLite has no column comments).*', '',
         'Database: Cloudflare D1 `leaf-logger` (behind leaf.briefbudget.com). Raw log files: R2 bucket `leaf-logs`.',
         'How the data gets there: the logger uploads its SD-card files (`logs`); the GitHub Actions workflow',
         '`decode` runs `tools/leafdb.py sync` every 30 minutes and turns new files into one row per minute (`minutes`)',
         'plus fault codes (`faults`). What the logger asks the car for, and how often: `leaf-diag-polling.md`.', '',
         'Ask it from the Worker: `/api/dictionary`, `/api/keys`, `/api/readings?key=tyre_fl_psi,climate_kw&since=<unix>`,',
         '`/api/faults`, `/api/inventory`. Or with wrangler:', '',
         '```bash', "npx wrangler d1 execute leaf-logger --remote --command \"SELECT minute, avg FROM readings WHERE key = 'tyre_fl_psi' ORDER BY minute DESC LIMIT 20\"", '```', '',
         '## Tables', '']
    for name, about, cols in TABLES:
        L += [f'### `{name}`', '', about, '']
        if cols:
            L += ['| Column | Type | Unit | Meaning |', '|---|---|---|---|']
            L += [f'| `{c[0]}` | {c[1]} | {c[2] or ""} | {c[3]} |' for c in cols]
            L.append('')
    kinds = {}
    for k in keys:
        kinds.setdefault(k[1], []).append(k)
    L += ['## Reading keys', '', f'{len(keys)} keys. `this_car` decodes win where they disagree with the open database.', '']
    titles = {'this_car': 'Checked on this car', 'diag': 'From diagnostic answers', 'gps': 'GPS',
              'broadcast': 'Open Leaf database (broadcast signals)'}
    for kind in ['this_car', 'diag', 'gps', 'broadcast']:
        ks = kinds.get(kind, [])
        L += [f'### {titles[kind]} ({len(ks)})', '', '| Key | From | Unit | Meaning | Status |', '|---|---|---|---|---|']
        for k in ks:
            if kind == 'diag' and re.search(r'_(0[2-9]|[1-9]\d)_v$', k[0]):
                continue  # cells 2..96: same as cell_01_v
            about = (k[7] or '').replace('|', '/').replace('\n', ' ')
            if kind == 'diag' and k[0] == 'cell_01_v':
                about += ' (keys cell_01_v ... cell_96_v)'
            L.append(f'| `{k[0]}` | {k[2]} | {k[6] or ""} | {about[:160]} | {k[8]} |')
        L.append('')
    return '\n'.join(L)


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        sys.exit(1)

    def opt(name, default=None):
        if name in a:
            i = a.index(name)
            v = a[i + 1]
            del a[i:i + 2]
            return v
        return default
    cmd = a.pop(0)
    if cmd == 'seed':
        sys.stdout.write(seed_sql())
    elif cmd in ('decode', 'show'):
        device = opt('--device', 'leaf-logger')
        log_id = opt('--log-id')
        off = opt('--offset')
        dec = Decoder()
        for f in a:
            dec.feed(open(f, 'rb').read(), float(off) if off else None)
        if cmd == 'decode':
            print('\n'.join(decode_sql(dec, device, int(log_id) if log_id else None)))
        else:
            for mi, rd, fr, an in dec.rows():
                print(time.strftime('%Y-%m-%d %H:%M', time.gmtime(mi)), f'{len(rd)} readings, {len(fr)} IDs, {len(an)} answers')
                for k in sorted(rd):
                    print(f'   {k:40s} {rd[k]}')
                for k in sorted(an):
                    print(f'   {k:40s} {an[k]}')
            for (u, c), v in sorted(dec.faults.items()):
                print('fault', u, c, v)
    elif cmd == 'sync':
        redo = '--redo' in a
        sync(int(opt('--max', '60')), redo)
    elif cmd == 'docs':
        p = os.path.join(ROOT, 'docs', 'reference', 'leaf-database.md')
        open(p, 'w').write(docs() + '\n')
        print('wrote', p)
    else:
        print(__doc__)
        sys.exit(1)


if __name__ == '__main__':
    main()
