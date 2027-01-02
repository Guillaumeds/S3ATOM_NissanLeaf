# Which speed is best on which slope

Worked out on 2 January 2027 from all 550 recorded files (11 December 2026 to 2 January 2027, 351 km). To do it again with
more drives: `tools/slope_speed/analyse.py`. Speeds are real km/h; the dash shows 1.12 x that (80 real = 90 shown).

## Short answer

- **The slope hardly changes the best speed.** A hill costs the same extra energy per km at any speed: 51 Wh/km for each 1 %. Hold
  one steady speed. Going 10 slower up a 3 % hill and faster down to arrive at the same time costs about 2 % more energy.
- **Hills are nearly free.** Up and down 3 % uses as much as the flat; up and down 5 % about 4 % more (80 km/h).
- **The weak cell sets the limit uphill.** With under about 80 gids, more than 20 kW for a minute took cell 18 under 3.0 V
  in 11 of 21 readings, nearly all in one climb (31 December). Steepest climbs at 20 kW: see the last table.
- **Downhill, don't speed up.** At 80 km/h a 3 % descent uses nothing; steeper charges the battery.

## Battery use, Wh/km, heater off

| km/h | -5 % | -3 % | -2 % | -1 % | flat | +1 % | +2 % | +3 % | +5 % |
|---|---|---|---|---|---|---|---|---|---|
| 50 | -123 | -31 | 14 | 65 | 117 | 168 | 219 | 270 | 373 |
| 60 | -114 | -23 | 24 | 75 | 126 | 178 | 229 | 280 | 383 |
| 70 | -103 | -12 | 36 | 88 | 139 | 190 | 241 | 293 | 395 |
| 80 | -90 | 1 | 51 | 102 | 154 | 205 | 256 | 307 | 410 |
| 90 | -75 | 17 | 68 | 120 | 171 | 222 | 273 | 324 | 427 |
| 100 | -58 | 37 | 88 | 139 | 190 | 241 | 293 | 344 | 446 |

A heater taking 2.1 kW more adds 2,150 / speed: 43 Wh/km at 50, 27 at 80.

## Fastest whole trip, charging included

Driving faster saves time but the extra energy has to be charged. The best speed depends on the charging power, not on the slope:

| Charging power | flat | 3 % up | 3 % down | 90 % range, flat |
|---|---|---|---|---|
| 4 kW (the only fast charge recorded, 75 % full, 7 °C) | 59 | 59 | 62 | 58-64 |
| 10 kW | 79 | 77 | 82 | 76-84 |
| 20 kW | 98 | 96 | 99 | 95-105 |
| 40 kW | 122 | 120 | 124 | 118-130 |

The best point is flat: at 10 kW everything from 70 to 90 km/h is within 2 minutes per 100 km. At 20 kW, 80 instead of 98 costs 4. If the
trip needs no charge, slower only costs time. For least energy, slower is always better, down to about 30 km/h.

## Fastest speed that stays under a battery power

| | flat | +1 % | +2 % | +3 % | +4 % | +5 % | +6 % |
|---|---|---|---|---|---|---|---|
| 15 kW | 88 | 75 | 64 | 54 | 47 | 40 | 36 |
| 20 kW | 102 | 90 | 78 | 68 | 60 | 53 | 47 |
| 25 kW | 113 | 101 | 90 | 80 | 72 | 64 | 57 |

## How it was done, and how sure it is

- **Slope** is the car's own sensor (`0x292` minus the change of speed, / 9.81). Over 496 pieces of 500 m it follows the GPS climb: correlation
  0.92, 0.45 % slope apart, 0.37 % once its offset (-0.35 to +0.69 %) is set per drive.
- **Motor work** (torque x speed) over 743 pieces of 250 m without braking fits mass x climb + 70 Wh/km + 0.0099 v². The mass comes out
  at 1,779 kg, rotating parts included. Losses between battery and motor are added from 6,847 steady seconds.
- Each of 12 drives predicted from the others: battery use typically 5 % off; one was 23 % too low.
- A hill may cost slightly more at speed (1.3 Wh/km per 1 % and 10 km/h, 90 % range 0.5-2.1). Not in the tables; it would
  lower the best speed uphill a little.

**Too thin to tell**

- Above 90 km/h: 6.7 km, almost none of it on slopes over 1 %. Above 100 is pure extrapolation.
- Slopes over 3 %: 2.7 km up and 4.1 km down, hardly any over 5 %.
- Charging power: one fast charge, at 4 kW. This matters more than anything else here.
- The 20 kW limit rests mostly on one climb. Above 80 gids only 9 readings exist at that power.
- Wind and wet roads were not separated.

## Recorded from now on

The raw files have always held the slope sensor. The `minutes` table gets it as `slope_pct` for files decoded from this version on; the
minute's average is 0.4 % slope off GPS (109 pairs of minutes).
