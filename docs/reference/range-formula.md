# The distance-left formula

Version 1, 2 January 2027. Code: `tools/range/range_formula.h`. The logger uses it as it is and does not change it; a review of new drives
decides whether the constants should change (`tools/range/backtest.py`). There is no safety margin in it.

## The formula

    km left = (charge % - 20) x 175 Wh / (Wh per km)

- **Charge %** is the battery controller's own (LBC group 1, `0x55B`), not the dash's.
- **20 %** is where the car's energy figure (gids) reaches zero. The lowest seen is 23.0 % with 15 gids and 24.5 % with 23 gids, both on
  12 December, so the last 3 % is a straight line drawn on.
- **175 Wh** is what the battery gave for each 1 %, averaged over 11 drives with measured current (single drives: 137 to 225).

| | Wh per km |
|---|---|
| **Carry on like this** | 3/4 x the use of about the last 8 km, everything included, + 1/4 x what the speed of the last 700 m costs in this drive's style with the heating of the last 10 minutes |
| **Steady speed v** (real km/h) | 1.11 x (80.4 + 0.0105 v²) + (heating + 350 W) / v |

The 1.11 is what real roads cost over a flat, steady one: hills, bends, junctions (middle of 13 drives; 0.97 to 1.49). The first kilometres of a drive lean on
150 Wh/km. Gentle driving at 60 on the dash without heating comes to 128 Wh/km.

## How good it is

Replayed over all drives to 2 January: 244 checks in 13 trips, each asking "how far until the charge is at the level it had 10, 15, 20 or 30 km later?"

| | Leans | Typical miss |
|---|---|---|
| Formula, by the controller's charge | 0 % | 16 % |
| Formula, by the dash's energy figure (gids) | 17 % high | 28 % |
| The dash's own range (gids x 0.536 km) | 61 % high | 72 % |

The constants come from these same drives. With each trip left out in turn while fitting, the gids row had a median miss of 27 %.

The forecast of distance driven + distance left stayed between 20 and 26 km on both 12 December drives that ran low, and between 58 and 67 km on
31 December.

**What it can't see: the weak cell giving up early.** On 31 December, battery at 7-11 °C and a 4-5 % climb at over 20 kW, the turtle lamp came on after 21 km, with
this formula still showing about 40. Afterwards the car recovered. The formula says how much energy is left, not whether the car will give full power.

## What was tried and was no better

Scored on trips left out of the fit, checks of 10 km and more:

- Fixed energy per gid (the logger's first formula): median miss 36 %. Gids fall in jumps when cell 18 sags and partly come back.
- Learning the energy per gid during the drive: the same as a fixed value.
- Correcting for battery temperature, power, the weak cell's gap or the missing gids: 26 to 39 %, no real gain over 27 %. The effect is real (the cell
  sags about three times as much at 7-10 °C as at 22 °C), but the drives are too few to size it. Look again when there are more cold drives.
- Energy use from the present speed alone: 15 % off over the next 10 km, against 9 % for the recent average. A quarter of it costs nothing and lets the
  figure follow a change of speed.

## Heating so far

On while driving 23 % of the time, 1.0 kW from the battery when on. Below 6 °C outside it ran 57 % of the time.

## Most useful next drives

Long drives that end below 30 %, cold ones above all. Only two have gone below 35 %.
