#!/usr/bin/env python3
"""Downloads the logger's raw files (R2 bucket leaf-logs) and turns each into a CSV of one line per second.

  python3 tools/fetch_logs.py DIR          DIR/raw/0123.bin and DIR/csv/0123.csv; files already there are skipped
Needs CLOUDFLARE_API_TOKEN and g++."""
import concurrent.futures
import json
import os
import subprocess
import sys
import time
import urllib.request

ACCOUNT = 'https://api.cloudflare.com/client/v4/accounts/f9182d7b8ac3c10c1edcb8699f39d76c'
HERE = os.path.dirname(os.path.abspath(__file__))


def call(path, body=None):
    q = urllib.request.Request(ACCOUNT + path, data=json.dumps(body).encode() if body else None, headers={
        'Authorization': 'Bearer ' + os.environ.get('CLOUDFLARE_API_TOKEN', ''), 'Content-Type': 'application/json'})
    return urllib.request.urlopen(q, timeout=60).read()


def main():
    out = sys.argv[1]
    raw, csv = os.path.join(out, 'raw'), os.path.join(out, 'csv')
    os.makedirs(raw, exist_ok=True)
    os.makedirs(csv, exist_ok=True)
    extract = os.path.join(out, 'extract')
    subprocess.run(['g++', '-O2', '-o', extract, os.path.join(HERE, 'slope_speed', 'extract.cpp')], check=True)
    db = json.loads(call('/d1/database?name=leaf-logger'))['result'][0]['uuid']
    rows = json.loads(call(f'/d1/database/{db}/query', {'sql': 'SELECT id, size, r2_key FROM logs ORDER BY id'}))['result'][0]['results']

    def one(x):
        b, c = os.path.join(raw, f"{x['id']:04d}.bin"), os.path.join(csv, f"{x['id']:04d}.csv")
        for n in range(4):
            if os.path.exists(b) and os.path.getsize(b) == x['size']:
                break
            try:
                data = call('/r2/buckets/leaf-logs/objects/' + x['r2_key'])
                open(b, 'wb').write(data)
            except OSError as e:
                print(x['id'], e)
                time.sleep(2 ** n)
        else:
            return 1
        if not os.path.exists(c):
            with open(c + '.part', 'w') as f:
                subprocess.run([extract, b, str(x['id'])], stdout=f)
            os.replace(c + '.part', c)
        return 0
    with concurrent.futures.ThreadPoolExecutor(12) as ex:
        failed = sum(ex.map(one, rows))
    print(f'{len(rows)} files, {failed} failed')
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
