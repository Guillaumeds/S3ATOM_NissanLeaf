#!/bin/sh
# Encoder (firmware/leaf_logfmt.h) against the Python decoder (tools/leaflog.py): 200,000 random frames.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
g++ -O2 -Wall -I../firmware test_logfmt.cpp -o "$T/t"
"$T/t" "$T/t.bin" "$T/ref.txt"
python3 - "$T" <<'PY'
import sys
import leaflog
d = sys.argv[1]
got = [f"{r['ms']} {r['id']:X} {int(r['ext'])} {r['data'].hex().upper()}" for r in leaflog.decode(open(d + '/t.bin', 'rb').read()) if r['type'] == 'can']
ref = open(d + '/ref.txt').read().split('\n')[:-1]
assert got == ref, 'decoded frames differ'
print('ok:', len(got), 'frames round-trip')
PY
rm -rf "$T"
