#!/usr/bin/env python3
"""Checks tools/leafdb.py on made-up frames (no log file needed). Run: python3 tools/test_leafdb.py"""
import glob
import os
import sqlite3
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import leafdb  # noqa: E402

T = 1797500000.0
d = leafdb.Decoder()
# broadcast: front-left tyre 24.25 psi, warning flag set
d.frame(T, 0x385, bytes([0x1C, 0x04, 0x80, 97, 0x80, 0x80, 0, 0]))
# BCM fault codes over UDS: request 19 02 FF, answer 59 02 FF + C1704 (failure type 00, status 2F)
d.frame(T + 1, 0x745, bytes([0x03, 0x19, 0x02, 0xFF, 0, 0, 0, 0]))
d.frame(T + 1, 0x765, bytes([0x10, 0x0B, 0x59, 0x02, 0xFF, 0x57, 0x04, 0x00]))
d.frame(T + 1, 0x765, bytes([0x21, 0x2F, 0x57, 0x05, 0x00, 0x40, 0, 0]))   # C1705 only "not tested yet": not a fault
# LBC group 4 over ISO-TP multi-frame (first frame + one consecutive frame)
d.frame(T + 2, 0x79B, bytes([0x02, 0x21, 0x04, 0, 0, 0, 0, 0]))
d.frame(T + 2, 0x7BB, bytes([0x10, 0x0D, 0x61, 0x04, 0x02, 0x5C, 0x0B, 0x02]))
d.frame(T + 2, 0x7BB, bytes([0x21, 0x61, 0x0B, 0xFF, 0xFF, 0xFF, 0x02, 0x65]))
# LBC group 1: pack current from bytes 8-11 (not 2-5), 12 V from 22-23 (a real answer, 31 Dec 2026)
g1 = bytes.fromhex('6101FFFFF7CC0287FFFFF97FFFFFFFFF0A7E288A8BFF32CC038700FF0ABA00083E43000729A28000010000')
d.frame(T + 2.5, 0x79B, bytes([0x02, 0x21, 0x01, 0, 0, 0, 0, 0]))
d.frame(T + 2.5, 0x7BB, bytes([0x10, len(g1)]) + g1[:6])
for n in range(6, len(g1), 7):
    d.frame(T + 2.5, 0x7BB, bytes([0x20 | ((n - 6) // 7 + 1)]) + g1[n:n + 7])
# climate 3 kW; gids: one frame with the gids left, one with the size when new; torque x speed; steering
d.frame(T + 3, 0x510, bytes([0, 0, 0, 24, 0, 0, 0, 0]))
d.frame(T + 3, 0x5BC, bytes.fromhex('15C0645076425FFF'))
d.frame(T + 3, 0x5BC, bytes.fromhex('5DC0645076525FFF'))
d.frame(T + 3, 0x180, bytes([0, 0, 0x06, 0x40, 0, 0, 0, 0]))   # no speed yet: no power
d.frame(T + 3, 0x176, bytes([0, 0, 0x0B, 0xB8, 0, 0, 0]))      # 3000 rpm
d.frame(T + 3, 0x180, bytes([0, 0, 0xF9, 0xC0, 0, 0, 0, 0]))   # -100 counts = -30.5 Nm
d.frame(T + 3, 0x176, bytes([0xFF] * 4 + [0, 0, 0]))           # no value
d.frame(T + 3, 0x002, bytes([0x9C, 0xFF, 0, 7, 0]))
d.frame(T + 3, 0x5A9, bytes.fromhex('8216801144200000'))           # a real frame, 12 Dec 2026, climate off
d.frame(T + 3, 0x292, bytes([0x7E, 0xC7, 0xFF, 0x80, 0x20, 0, 0, 0]))   # at rest
d.frame(T + 3, 0x355, bytes([0x1B, 0xBC, 0x1F, 0x40, 0, 0x60, 0]))      # dash shows 80
d.frame(T + 3, 0x50D, bytes([0, 0, 0, 0, 0, 0x08, 0, 0]))
# a fault-code list still arriving when the next question goes out: not a group 1 answer
dtc = bytes.fromhex('5902') + bytes(range(1, 61))
d.frame(T + 2.6, 0x79B, bytes([0x03, 0x19, 0x02, 0xFF, 0, 0, 0, 0]))
d.frame(T + 2.6, 0x7BB, bytes([0x10, len(dtc)]) + dtc[:6])
d.frame(T + 2.6, 0x79B, bytes([0x02, 0x21, 0x01, 0, 0, 0, 0, 0]))
for n in range(6, len(dtc), 7):
    d.frame(T + 2.6, 0x7BB, bytes([0x20 | (((n - 6) // 7 + 1) & 15)]) + dtc[n:n + 7])
# a refused request
d.frame(T + 3, 0x797, bytes([0x03, 0x22, 0x12, 0x03, 0, 0, 0, 0]))
d.frame(T + 3, 0x79A, bytes([0x03, 0x7F, 0x22, 0x31, 0, 0, 0, 0]))

(mi, rd, fr, an), = list(d.rows())
assert mi == int(T // 60) * 60
assert rd['tyre_fl_psi'][3] == 24.25, rd['tyre_fl_psi']
assert rd['tyre_warning'][3] == 1
assert rd['batt_temp1_c'][3] == 11 and rd['batt_temp2_c'][3] == 11, rd
assert 'batt_temp3_c' not in rd  # FF = no sensor
assert abs(rd['batt_current_a'][3] - -1665 / 1024) < 1e-4, rd['batt_current_a']
assert rd['batt_current_a'][4] == rd['aux_12v_v'][4] == 1 and rd['aux_12v_v'][3] == 13.004 and abs(rd['batt_volts'][3] - 358.39) < 1e-6, rd['batt_volts']
assert [round(rd[k][3], 2) for k in ('range_climate_effect_km', 'economy_no_climate', 'economy_with_climate')] == [2, 6.9, 6.6]
assert abs(rd['accel_forward_ms2'][3]) < 0.01 and rd['dash_speed_kmh'][3] == 80 and rd['turtle_lamp'][3] == 1
assert rd['climate_kw'][3] == 3.0, rd['climate_kw']
assert rd['gids'][1:] == [87, 87, 87, 1] and rd['gids_when_new'][3] == 375, rd['gids']
assert rd['motor_kw'][4] == 1 and abs(rd['motor_kw'][3] - -9.5819) < 1e-3, rd['motor_kw']
assert rd['motor_rpm'][1:] == [3000, 3000, 3000, 1]
assert rd['steering_deg'][3] == -10
assert not set(rd) & {'batt_current2_a', 'SteeringAngle', 'LB_Remain_Capacity'}
assert an['LBC 21 04'][1].startswith('6104025C0B'), an
assert an['VCM 22 12 03'][1] == '7F2231', an
assert an['BCM 19 02 FF'][0] == 1
assert d.faults[('BCM', 'C1704')][0] == '002F', d.faults
assert ('BCM', 'C1705') not in d.faults
assert fr['0x385'][0] == 1

# the SQL runs on SQLite (D1) and the views give the readings back
db = sqlite3.connect(':memory:')
for f in sorted(glob.glob(os.path.join(leafdb.ROOT, 'worker', 'migrations', '*.sql'))):
    db.executescript(open(f).read())
db.executescript(leafdb.seed_sql())
sql = '\n'.join(leafdb.decode_sql(d, 'leaf-logger', 1))
db.executescript(sql)
db.executescript(sql)  # a second upload of the same minute merges instead of failing
assert db.execute("SELECT last, unit FROM readings_explained WHERE key = 'tyre_fl_psi'").fetchone() == (24.25, 'psi')
assert db.execute("SELECT reads FROM faults WHERE code = 'C1704'").fetchone() == (2,)
assert db.execute("SELECT meaning FROM ref_dtc WHERE code = 'C1704'").fetchone()
assert db.execute("SELECT COUNT(*) FROM meta_columns WHERE table_name = 'minutes'").fetchone() == (5,)
# a redo takes out the old wrong readings, and nothing else
db.execute("UPDATE minutes SET readings = json_patch(readings, '{\"batt_current2_a\":[1,1,1,1,1]}')")
db.executescript('\n'.join(leafdb.redo_sql()))
left = {k for k, in db.execute('SELECT key FROM readings')}
assert not left & set(leafdb.STALE_KEYS) and 'tyre_fl_psi' in left and 'batt_volts' not in left
db.executescript(sql)
assert db.execute("SELECT last FROM readings WHERE key = 'climate_kw'").fetchone() == (3.0,)
# every key in a reading is explained in ref_keys
assert not db.execute('SELECT key FROM readings WHERE key NOT IN (SELECT key FROM ref_keys)').fetchall()
print('leafdb ok')
