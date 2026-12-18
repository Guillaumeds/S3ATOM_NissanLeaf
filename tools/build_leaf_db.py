#!/usr/bin/env python3
"""Build data/leaf/broadcast.json from the open CAN database (third_party/leaf_can_bus_messages) plus what was
seen and confirmed on this car (OVERLAY below). Re-run after editing OVERLAY or updating third_party:

    python3 tools/build_leaf_db.py
"""
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DBC_DIR = os.path.join(ROOT, 'third_party', 'leaf_can_bus_messages')
OUT = os.path.join(ROOT, 'data', 'leaf', 'broadcast.json')

# IDs the logger has seen on this car's Car-CAN (OBD 6/14), 11-13 Dec 2026, car in READY.
SEEN = [0x002, 0x02A, 0x174, 0x176, 0x180, 0x1CB, 0x1CC, 0x1D5, 0x1D6, 0x215, 0x216, 0x239, 0x245, 0x260, 0x280,
        0x284, 0x285, 0x286, 0x292, 0x2DE, 0x300, 0x351, 0x354, 0x355, 0x358, 0x35D, 0x385, 0x390, 0x421, 0x481,
        0x4F2, 0x509, 0x50A, 0x50D, 0x510, 0x54A, 0x54B, 0x551, 0x559, 0x55B, 0x56E, 0x576, 0x5A9, 0x5B3, 0x5BC,
        0x5C0, 0x5C5, 0x5E3, 0x5E4, 0x5E8, 0x5EB, 0x5F8, 0x5F9, 0x5FB, 0x5FC, 0x60D, 0x625, 0x6F6]

# Checked on this car (see docs/reference/leaf-can-this-car.md). 'warning' marks frames that carry warning or
# lamp state; tools/leafdiag.py reports every change in those.
OVERLAY = {
    0x385: {'name': 'TPMS', 'warning': True,
            'this_car': 'Tyre pressures bytes 2-5 x0.25 psi, 0 = no reading yet. Byte 3 = front left (car display, '
                        '18 Dec 2026). Warning flags: byte 0 0x0C->0x1C and byte 1 0x00->0x04 when the FL tyre went '
                        'low (17 Dec 2026).', 'status': 'confirmed'},
    0x510: {'this_car': 'byte 3 & 0x7F x0.25 kW = climate power (heater + A/C), confirmed 12-13 Dec 2026',
            'status': 'confirmed'},
    0x54B: {'this_car': 'byte 1 == 0x08 -> climate off; confirmed 12-13 Dec 2026', 'status': 'confirmed'},
    0x625: {'warning': True,
            'this_car': 'byte 1: 0x00 off, 0x40 parking, 0x50 dipped, 0x60 full beam; confirmed 13 Dec 2026',
            'status': 'confirmed'},
    0x60D: {'warning': True, 'this_car': 'bytes 0/1 change with the lights (13 Dec 2026)', 'status': 'seen'},
    0x55B: {'this_car': 'SOC ((b0<<2)|(b1>>6))/10 %, plausible', 'status': 'plausible'},
    0x5BC: {'this_car': 'GIDs (b0<<2)|(b1>>6); frame looks multiplexed on the ZE0', 'status': 'plausible'},
    0x260: {'this_car': 'motor kW reads 10-30 % low vs LBC; poor in regen', 'status': 'plausible'},
    0x50D: {'warning': True, 'status': 'unchecked', 'this_car': 'ready / charge / EV system warning lamps per DBC'},
    0x5C0: {'warning': True, 'status': 'unchecked', 'this_car': 'LB_Diagnosis_Trouble_Code in byte 7 per DBC'},
    0x5B3: {'warning': True, 'status': 'unchecked', 'this_car': 'battery health / instrument data per DBC and OBD manual'},
    0x5C5: {'warning': True, 'status': 'unchecked', 'this_car': 'parking brake, odometer per OVMS / OBD manual'},
    0x358: {'warning': True, 'status': 'unchecked', 'this_car': 'BCM: indicators, alarm per OBD manual / OVMS'},
    0x35D: {'warning': True, 'status': 'unchecked', 'this_car': 'BCM system control; rear defogger bits per OVMS (2013+)'},
    0x1CB: {'warning': True, 'status': 'unchecked', 'this_car': 'brake / regen status'},
}
WARN_WORDS = re.compile(r'warn|lamp|light|fail|error|fault|dtc|malf|alarm|tpms|tire|tyre|turtle|limit', re.I)


def parse_dbc(path, bus):
    msgs = {}
    cur = None
    text = open(path, encoding='latin-1').read()
    for line in text.splitlines():
        m = re.match(r'BO_ (\d+) (\S+?):\s*(\d+)\s+(\S+)', line)
        if m:
            fid = int(m.group(1))
            cur = msgs.setdefault(fid, {'id': '0x%03X' % fid, 'name': m.group(2), 'dlc': int(m.group(3)),
                                        'sender': m.group(4), 'bus': bus, 'signals': []})
            continue
        m = re.match(r'\s+SG_ (\S+)\s*(M|m\d+)?\s*:\s*(\d+)\|(\d+)@(\d)([+-]) \(([^,]+),([^)]+)\) \[[^]]*\] "([^"]*)"',
                     line)
        if m and cur is not None:
            cur['signals'].append({'name': m.group(1), 'mux': m.group(2) or None, 'start': int(m.group(3)),
                                   'len': int(m.group(4)), 'byte_order': 'intel' if m.group(5) == '1' else 'motorola',
                                   'signed': m.group(6) == '-', 'scale': float(m.group(7)),
                                   'offset': float(m.group(8)), 'unit': m.group(9)})
    for m in re.finditer(r'CM_ SG_ (\d+) (\S+) "((?:[^"\\]|\\.)*)";', text, re.S):
        fid = int(m.group(1))
        for s in msgs.get(fid, {}).get('signals', []):
            if s['name'] == m.group(2):
                s['comment'] = ' '.join(m.group(3).split())
    for m in re.finditer(r'CM_ BO_ (\d+) "((?:[^"\\]|\\.)*)";', text, re.S):
        fid = int(m.group(1))
        if fid in msgs and m.group(2).strip():
            msgs[fid]['comment'] = ' '.join(m.group(2).split())
    return msgs


def main():
    car = parse_dbc(os.path.join(DBC_DIR, 'CAR-can_AZE0.dbc'), 'Car-CAN (AZE0 database)')
    ev = parse_dbc(os.path.join(DBC_DIR, 'EV-can_ZE0.dbc'), 'EV-CAN (ZE0 database)')
    out = []
    for fid in sorted(set(car) | set(SEEN) | set(OVERLAY)):
        e = dict(car.get(fid) or ev.get(fid) or {'id': '0x%03X' % fid, 'name': None, 'signals': [],
                                                  'bus': 'not in database'})
        if fid not in car and fid in ev:
            e['bus'] = 'EV-CAN (ZE0 database), also seen on Car-CAN' if fid in SEEN else e['bus']
        e['seen_on_this_car'] = fid in SEEN
        ov = OVERLAY.get(fid, {})
        e['warning'] = bool(ov.get('warning')) or any(WARN_WORDS.search(s['name'] + ' ' + s.get('comment', ''))
                                                      for s in e['signals'])
        if ov.get('name') and not e.get('name'):
            e['name'] = ov['name']
        if 'this_car' in ov:
            e['this_car'] = ov['this_car']
        e['status'] = ov.get('status', 'database only' if fid not in SEEN else 'seen, not decoded')
        e['source'] = 'third_party/leaf_can_bus_messages' + (' + this car' if fid in SEEN else '')
        out.append(e)
    evonly = [dict(v, seen_on_this_car=False, status='EV-CAN only (not on our cable)',
                   source='third_party/leaf_can_bus_messages/EV-can_ZE0.dbc',
                   warning=any(WARN_WORDS.search(s['name'] + ' ' + s.get('comment', '')) for s in v['signals']))
              for k, v in sorted(ev.items()) if k not in car and k not in SEEN]
    data = {'_about': 'Broadcast CAN frames: Car-CAN (OBD 6/14, what the logger reads) from CAR-can_AZE0.dbc merged '
                      'with what was seen/confirmed on this 2010 ZE0, then EV-CAN-only frames for reference. '
                      'Generated by tools/build_leaf_db.py; edit OVERLAY there, not this file.',
            'car_can': out, 'ev_can_only': evonly}
    with open(OUT, 'w') as f:
        json.dump(data, f, indent=1)
    print(f'car_can {len(out)} frames ({sum(e["seen_on_this_car"] for e in out)} seen on this car, '
          f'{sum(e["warning"] for e in out)} flagged warning), ev_can_only {len(evonly)}')


if __name__ == '__main__':
    main()
