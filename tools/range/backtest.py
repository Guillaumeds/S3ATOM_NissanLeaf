#!/usr/bin/env python3
"""How good is the range formula on the recorded drives, and would other constants do better?

  python3 tools/fetch_logs.py DIR; python3 tools/range/backtest.py DIR/csv [--since 2027-01-02]
Explained in docs/reference/range-formula.md. --since scores only drives from that day on (the constants were set before)."""
import glob
import io
import os
import subprocess
import sys
import tempfile

import numpy as np
import pandas as pd

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'slope_speed'))
from analyse import COLS  # noqa: E402

EMPTY, WH = 20, 175            # as in range_formula.h
GIDS_50, GIDS_SLOPE = 104, 2.43   # gids at 50 % charge, and gids per 1 % above it (typical, drives of Dec 2026)


def load(folder):
    d = pd.concat([pd.read_csv(f, names=COLS) for f in glob.glob(folder + '/*.csv') if os.path.getsize(f)])
    d['first'] = d.groupby('boot')['id'].transform('min')
    d['unix'] = d.unix.fillna(d.sec + (d.unix - d.sec).groupby(d.boot).transform('median'))
    d = d.groupby(['first', 'boot', 'sec']).mean().reset_index()
    out = []
    for f, g in d.groupby('first'):
        if g.soc.isna().all() or g.unix.isna().all():
            continue
        g = g.set_index('sec')
        g = g.reindex(range(g.index[0], g.index[-1] + 1))
        g['first'] = f
        for c in ('soc', 'gids', 'mk', 'cl', 'tb', 'ot', 'unix'):
            g[c] = g[c].interpolate(limit_direction='both')
        amps = (-g.bi.where(g.bi.abs() < 250)).interpolate(limit=2)
        guess = (np.where(g.mk > 0, g.mk / .91, g.mk * .9) + g.cl * 1.2 + .4) * 1000 / 365    # not asked: from the motor
        g['batt'] = amps.fillna(pd.Series(guess, g.index)) * (330 + .45 * g.soc) / 1000
        g['v'] *= 1.007
        out.append(g.reset_index())
    return pd.concat(out, ignore_index=True).dropna(subset=['v', 'soc'])


def replay(d):
    with tempfile.TemporaryDirectory() as t:
        exe = os.path.join(t, 'replay')
        subprocess.run(['g++', '-O2', '-o', exe, os.path.join(HERE, 'replay.cpp')], check=True)
        x = d[['first', 'sec', 'v', 'batt', 'cl']].assign(o=.35, soc=d.soc, g=d.gids).fillna(0)
        r = subprocess.run([exe], input=x.to_csv(sep=' ', header=False, index=False), capture_output=True, text=True, check=True)
    o = pd.read_csv(io.StringIO(r.stdout), sep=' ', names='first sec v batt cl o soc gids km gentle wh'.split())
    o['unix'], o['tb'] = d.unix.to_numpy(), d.tb.to_numpy()
    t = o.groupby('first').unix.agg(['min', 'max'])           # drives less than 90 min apart count as one
    o['trip'] = o['first'].map((t['min'] - t['max'].shift() > 5400).cumsum())
    return o


def score(o):
    rows = []
    for c, g in o.groupby('trip'):
        k = (g.v / 3600).cumsum().to_numpy()
        gids, soc, wh = g.gids.rolling(5, min_periods=1).median().to_numpy(), g.soc.to_numpy(), g.wh.to_numpy()
        for a in np.arange(1, k[-1] - 10, 1):
            i = np.searchsorted(k, a)
            for far in (10, 15, 20, 30):
                j = np.searchsorted(k, a + far)
                if j >= len(k) or gids[i] - gids[j] < 12:
                    continue
                at = EMPTY + (50 - EMPTY) * gids[j] / GIDS_50 if gids[j] < GIDS_50 else 50 + (gids[j] - GIDS_50) / GIDS_SLOPE
                rows.append((c, pd.to_datetime(g.unix.iloc[0], unit='s').strftime('%d %b'), far, g.tb.iloc[i],
                             (soc[i] - at) * WH / wh[i], (soc[i] - soc[j]) * WH / wh[i], .536 * (gids[i] - gids[j])))
    return pd.DataFrame(rows, columns='trip day far battC to_gids to_charge dash'.split())


def main():
    o = replay(load(sys.argv[1]))
    if '--since' in sys.argv:
        o = o[o.unix >= pd.Timestamp(sys.argv[sys.argv.index('--since') + 1]).timestamp()]
    r = score(o)
    if r.empty:
        sys.exit('No trip of 11 km or more in these files: nothing to score.')
    w = 1 / r.groupby(['trip', 'far']).trip.transform('size')
    print(f'{len(r)} checks over 10-30 km, {r.trip.nunique()} trips')
    for c, what in (('to_gids', 'km until the dash charge (gids) fell to a later value'),
                    ('to_charge', 'km until the controller charge fell to a later value'), ('dash', "the dash's own range")):
        e = np.log(np.maximum(.3, r[c]) / r.far)
        r['e_' + c] = e
        print(f'  {what:56s} leans {np.exp(np.average(e, weights=w)) - 1:+.0%}, misses by {np.exp(e.abs().median()) - 1:.0%} (median)')
    print((np.exp(r.groupby(['trip', 'day'])[['e_to_gids', 'e_to_charge', 'e_dash']].mean()) - 1).round(2).to_string())
    print('\nWh given for each 1 % of charge, and the lowest charge reached (gids 0 = EMPTY_PCT)')
    for f, g in o.groupby('first'):
        ds = g.soc.iloc[0] - g.soc.iloc[-1]
        if ds > 7 or g.soc.min() < 30:
            print(f"  {pd.to_datetime(g.unix.iloc[0], unit='s'):%d %b %H:%M}  {g.batt.sum() / 3.6 / ds:4.0f} Wh per %,  down to {g.soc.min():.1f} %, {g.gids.min():.0f} gids,"
                  f" battery {g.tb.mean():.0f} C" if ds > 0 else '')


if __name__ == '__main__':
    main()
