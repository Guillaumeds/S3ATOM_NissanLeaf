#!/usr/bin/env python3
"""What does this car use at each speed and slope, and which speed is best? Explained in docs/reference/slope-speed.md.

  g++ -O2 -o /tmp/extract tools/slope_speed/extract.cpp
  for each logger file:  /tmp/extract FILE.BIN NUMBER > DIR/NUMBER.csv
  python3 tools/slope_speed/analyse.py DIR          (needs numpy, pandas, scipy; about half a minute)
"""
import glob
import os
import sys

import numpy as np
import pandas as pd
from scipy.optimize import least_squares

COLS = ('id,boot,sec,unix,v,acc,tq,mk,mpos,mneg,cl,yaw,brk,ot,gids,osum,msum,bi,bv,lat,lon,alt,gs,hdop,fix,sat,gear,'
        'cmin,cno').split(',')
G = 9.81
PACK_OHM = 0.1             # assumed: heat inside the battery. Hardly changes the result
V = np.arange(30, 131, 1.0)


def load(folder):
    d = pd.concat([pd.read_csv(f, names=COLS) for f in glob.glob(folder + '/*.csv') if os.path.getsize(f)])
    d['first'] = d.groupby('boot')['id'].transform('min')
    d = d.groupby(['first', 'boot', 'sec']).mean().reset_index()     # a file change splits a second in two
    out = []
    for k, (_, g) in enumerate(d.groupby(((d.boot != d.boot.shift()) | (d.sec.diff() > 3)).cumsum())):
        if len(g) < 30:
            continue
        g = g.set_index('sec')
        g = g.reindex(np.arange(g.index[0], g.index[-1] + 1))
        for c in ('v', 'acc', 'mk', 'mpos', 'mneg', 'cl', 'brk', 'gids', 'unix'):
            g[c] = g[c].interpolate(limit=3)
        g['boot'], g['run'] = g.boot.ffill(), k
        g['v'] *= 1.007                                              # 0x284 reads 0.7 % under GPS
        g['dv'] = np.gradient((g.v / 3.6).to_numpy())
        g['slope'] = (g.acc - g.dv) / G * 100
        g['alt'] = g.alt.where((g.fix > 0) & (g.sat >= 6) & ~(g.hdop > 2) & (g.alt != 0))
        g['x'] = (g.v / 3.6).fillna(0).cumsum()
        g['pb'] = -(g.bi.where(g.bi.abs() < 250) * g.bv) / 1000      # kW from the battery
        g['aux'] = g.cl * 1.2 + g.osum.rolling(30, center=True, min_periods=10).mean() * 0.072
        out.append(g.reset_index())
    return pd.concat(out, ignore_index=True)


def pieces(d, length):
    """The drives cut into pieces of `length` metres; the slope sensor's offset is set per drive from GPS height."""
    rows = []
    for _, g in d.groupby('run'):
        h = g.alt.interpolate(limit=5).rolling(5, center=True).mean().to_numpy()
        x, v, sl, mp, mn, pb = (g[c].to_numpy() for c in ('x', 'v', 'slope', 'mpos', 'mneg', 'pb'))
        brk, cl, i = g.brk.to_numpy(), g.cl.to_numpy(), 0
        while i < len(g) - 1:
            j = int(np.searchsorted(x, x[i] + length))
            if j >= len(g):
                break
            s = slice(i + 1, j + 1)
            bad = ~(v[s] > 3) | np.isnan(sl[s]) | np.isnan(mp[s])
            if not v[i] > 5 or bad.any():
                i += 1 + int(np.argmax(bad))
                continue
            w = np.diff(x[i:j + 1])
            rows.append((g.boot.iloc[0], w.sum(), j - i, v[s].mean(), ((v[j] / 3.6)**2 - (v[i] / 3.6)**2) / 7200,
                         (w * v[s]**2).sum() / w.sum(), (sl[s] * w).sum() / w.sum(), 100 * (h[j] - h[i]) / w.sum(),
                         (np.nansum(mp[s]) + np.nansum(mn[s])) / 3.6, (brk[s] > 0).mean(), cl[s].mean(),
                         np.nanmean(pb[s]) if np.isfinite(pb[s]).mean() >= 0.6 else np.nan))
            i = j
    w = pd.DataFrame(rows, columns='boot m s v ke v2 sensor gps W brk cl pb'.split())
    off = (w.gps - w.sensor).groupby(w.boot).agg(['size', 'median'])
    w['slope'] = w.sensor + w.boot.map(off['median'].where(off['size'] >= 6, 0)).fillna(0)
    return w


def terms(q):
    return np.c_[(q.slope / 100 * G + q.ke * 3600 / q.m) / 3.6, np.ones(len(q)), q.v2]


def fit_road(q):
    """Motor work per km = mass x (climb + gain of speed) + F + K v2. Returns kg, Wh/km, Wh/km per (km/h)2."""
    return least_squares(lambda p: terms(q) @ p - q.W / q.m * 1000, [1700, 70, .01], loss='soft_l1', f_scale=10,
                         x_scale=[1000, 50, .01]).x


def fit_loss(q):
    """Lost between battery and motor, kW = 0.15 + a |P| + b P2 + c v/100."""
    y = (q.pb - q.aux - q.mk - 0.15).to_numpy()
    a = np.c_[q.mk.abs(), q.mk**2, q.v / 100]
    return least_squares(lambda p: a @ p - y, [.05, .0005, .3], loss='soft_l1', f_scale=.5, bounds=(0, [.2, .01, 2])).x


def battery_kw(v, slope, road, loss, aux, inside=False):
    m = (road[0] * G * slope / 360 + road[1] + road[2] * v * v) * v / 1000
    p = m + 0.15 + loss[0] * abs(m) + loss[1] * m * m + loss[2] * v / 100 + aux
    return p + (p / 360)**2 * 1000 * PACK_OHM if inside else p


def quickest(slope, charge_kw, road, loss, aux):
    """Least minutes per km, driving plus putting the energy back."""
    return V[np.argmin(60 / V + 60 * battery_kw(V, slope, road, loss, aux, True) / V / charge_kw)]


def main():
    d = load(sys.argv[1])
    c = pieces(d, 500).dropna(subset=['gps'])
    print(f'slope sensor against GPS climb, {len(c)} pieces of 500 m: correlation {c.sensor.corr(c.gps):.2f}, '
          f'spread {(c.sensor - c.gps).std():.2f} %, with the offset set per drive {(c.slope - c.gps).std():.2f} %')
    w = pieces(d, 250)
    q = w[(w.brk < .02) & (w.v > 25)].dropna(subset=['slope', 'W'])
    steady = d[((d.mk - d.mk.shift()).abs() < 1.5) & ((d.mk - d.mk.shift(-1)).abs() < 1.5) & (d.v > 10) & d.pb.notna() & d.aux.notna()]
    road, loss = fit_road(q), fit_loss(steady)
    print('mass kg, F Wh/km, K:', road.round(4), ' losses:', loss.round(4), f' {len(q)} pieces')
    drives, by, sby = q.boot.unique(), dict(list(q.groupby('boot'))), dict(list(steady.groupby('boot')))
    rng, boots = np.random.default_rng(1), []
    for _ in range(100):
        p = rng.choice(drives, len(drives))
        boots.append((fit_road(pd.concat([by[b] for b in p])), fit_loss(pd.concat([sby[b] for b in p if b in sby]).sample(2000, random_state=1))))

    slopes = range(-5, 6)
    print('\nWh/km from the battery, heater off; columns: slope %', list(slopes))
    for v in range(50, 101, 10):
        print(v, [round(float(battery_kw(v, s, road, loss, .35)) / v * 1000) for s in slopes])
    print('\nquickest speed, charging included [90 % range from resampling the drives]')
    for kw in (4, 10, 20, 40):
        r = []
        for s in slopes:
            lo, hi = np.percentile([quickest(s, kw, a, b, .35) for a, b in boots], [5, 95])
            r.append(f'{quickest(s, kw, road, loss, .35):.0f} [{lo:.0f}-{hi:.0f}]')
        print(f'{kw} kW:', r)
    print('\nfastest speed that stays under a battery power')
    for cap in (15, 20, 25):
        print(f'{cap} kW:', {s: int(V[battery_kw(V, s, road, loss, .35) <= cap].max()) for s in range(7)})
    print('\nminutes per 100 km on the flat, driving + charging')
    for kw in (4, 10, 20, 40):
        print(f'{kw} kW:', {v: round(6000 / v + 6000 * battery_kw(v, 0, road, loss, .35, True) / v / kw) for v in range(60, 111, 10)})

    print('\neach drive predicted from the others: battery Wh/km')
    err = []
    for b in drives:
        t = by[b][by[b].pb.notna()]
        if len(t) < 8:
            continue
        r, lo = fit_road(q[q.boot != b]), fit_loss(steady[steady.boot != b])
        h, m = t.s / 3600, terms(t) @ r * t.m / 1e6 / (t.s / 3600)
        p = m + .15 + lo[0] * m.abs() + lo[1] * m * m + lo[2] * t.v / 100 + t.cl * 1.2 + .34
        km = t.m.sum() / 1000
        err.append((p * h).sum() / (t.pb * h).sum() - 1)
        print(f'  {km:5.1f} km  {(p * h).sum() / km * 1000:4.0f} predicted  {(t.pb * h).sum() / km * 1000:4.0f} real  {err[-1]:+.0%}')
    print(f'  typically {np.mean(np.abs(err)):.0%} off')

    print('\nkm recorded, slope % by speed')
    t = w[w.v > 25]
    print(t.pivot_table(index=pd.cut(t.slope, [-9, -3, -2, -1, 1, 2, 3, 9]), columns=pd.cut(t.v, [25, 40, 50, 60, 70, 80, 90, 105]),
                        values='m', aggfunc='sum', observed=False).div(1000).round(1).to_string())
    print('\nweakest cell under 3.0 V, by battery power over the last minute and gids (share of readings)')
    d['p60'] = d.groupby('run').pb.transform(lambda s: s.rolling(60, min_periods=10).mean())
    t = d[d.cmin.notna() & (d.v > 5) & d.p60.notna()]
    t = t.assign(low=t.cmin < 3000, n=1)
    print(t.pivot_table(index=pd.cut(t.gids, [0, 80, 130, 220]), columns=pd.cut(t.p60, [-50, 10, 15, 18, 20, 40]), values=['low', 'n'],
                        aggfunc='sum', observed=False).to_string())


if __name__ == '__main__':
    main()
