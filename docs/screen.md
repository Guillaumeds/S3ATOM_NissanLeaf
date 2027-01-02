# The logger's screen

At power-on the Serendipity film plays (8 s), then the pages. **Tap** or **swipe left**: next page. **Swipe right**:
the page before. **RES/+** and **SET/-** on the steering wheel do the same as the swipes
while cruise control is off (listening only, `0x239`). **Hold**: the pages change by themselves every 5 s, until the next tap or swipe. The whole film plays
between the last page and the first, in either direction; a tap or swipe skips it.

**Speeds are the ones the dashboard shows** (`0x355` bytes 2-3, 1.12 x the real speed: 80 shown is 71 real), so they can
be compared with the dash. The sums use the real speed (`0x284`). Distances are real.

| Page | Shows |
|---|---|
| Power | kW for driving now and on average (green = charging back), all heating together (cabin heater, rear window demister) now and on average, distance left |
| Range | Two distances: carrying on this way (speed of the last few seconds, heating averaged over about 10 minutes) and driving thriftily (60 on the dash or less, no heating). Below: heating average, share of the time on, times it came on, each half minute; and how hard this drive is against the earlier ones |
| Speed | Distance left at the speed of the last few seconds, and a curve of kWh per 100 km against speed on a flat road with the present heater; dashed above 100, where there are few recordings |
| Pace | Best speed for this slope, with the furthest-going and quickest speeds |
| Trip | km, Wh per km, where the energy went, energy won back, use of each kilometre |
| Battery | Weakest cell under load, the power to stay under, usable kWh, charge, capacity |
| Logger | Wi-Fi, SD card, car, GPS, power, cloud, firmware version |

## How sure the figures are

Code: `firmware/leaf_range.h` (plain C++). Checked on the drives of 12-31 December 2026.

- **Power** is measured: battery power (every second) less heater (`0x510` x 1.2) and the other loads.
- **Heating** is the climate figure plus the demister's share of the 12 V loads (about 0.35 kW, from 3 half-minutes of
  recordings). Seat warmers: no signal known, still counted as "other" until a parked test shows them.
- **Distance left** is an estimate. On 12 drives of 10 km and more it was right on average, typically 24 % off, and 8
  in 10 checks fell between 0.70 and 1.87 x what the drive really gave. On 31 December it was 2.7 x too high early
  in the drive: the weak cell only shows under load. It is the plain best estimate, with no safety
  margin: the driver adds their own (Guillaume, 2 January 2027). For comparison, the dash counts 80 Wh per gid; this car has
  given about 50 on longer drives (136 to 15 gids lasted 37 km on 12 December).
- **Energy per km** ahead was typically 16 % off. Above 90 km/h it is an extrapolation.
- **The curve** is the steady-speed fit of `docs/reference/slope-speed.md` times how this drive has compared with it over
  the last 8 km or so, plus the heater and other loads (with as many stops as over the last km). It is for a flat road.
- **Quickest speed** assumes 20 kW charging. No powerful fast charge is recorded yet. At 4 kW it would be about 65 km/h (real).
- **Slope** is from the car's acceleration sensor (`0x292`) less the change of speed, with its zero corrected by GPS
  height; `docs/reference/slope-speed.md` has the tests.
- **Stay under** comes from the weakest cell's voltage and an assumed 16 mV per kW, down to 3.1 V. Below 80 gids it is never more than
  20 kW: above that, cell 18 fell under 3.0 V in about half the recorded cases.
- The speed advice knows nothing about speed limits, traffic or where chargers are.

## How it is made

- `leaf_ui.h` the pages, `leaf_gfx.h` the drawing, `leaf_art.h` letters and logo (`tools/gen_screen_art.py`),
  `leaf_screen.h` film, touch and sending pictures to the screen. `tools/render_screens.sh` draws the pages on a PC.
- The film is `firmware/components/leaf_film/serendipity.bin`, 160 JPEGs at 20 a second (1.5 MB). To make it again
  (`npm pack three@0.170.0`, unpacked in THREE):
  `python3 tools/splash/shapes.py OUT/shapes.json; node tools/splash/film.js OUT THREE 20 3; python3 tools/splash/pack.py OUT 3 20 firmware/components/leaf_film/serendipity.bin`
- While the first film plays the SD card waits; car data collects in the 1 MB buffer and is written straight after.
