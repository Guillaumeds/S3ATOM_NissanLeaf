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
# a refused request
d.frame(T + 3, 0x797, bytes([0x03, 0x22, 0x12, 0x03, 0, 0, 0, 0]))
d.frame(T + 3, 0x79A, bytes([0x03, 0x7F, 0x22, 0x31, 0, 0, 0, 0]))

(mi, rd, fr, an), = list(d.rows())
assert mi == int(T // 60) * 60
assert rd['tyre_fl_psi'][3] == 24.25, rd['tyre_fl_psi']
assert rd['tyre_warning'][3] == 1
assert rd['batt_temp1_c'][3] == 11 and rd['batt_temp2_c'][3] == 11, rd
assert 'batt_temp3_c' not in rd  # FF = no sensor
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
# every key in a reading is explained in ref_keys
assert not db.execute('SELECT key FROM readings WHERE key NOT IN (SELECT key FROM ref_keys)').fetchall()
print('leafdb ok')
