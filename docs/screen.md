# The logger's screen

At power-on the Serendipity film plays (8 s), then the pages. **Tap** or **swipe left**: next page. **Swipe right**:
the page before. The **charge plug lock switch**
on the dash does the same: to auto = next, to lock = the one before; back to the middle does nothing. It works while
charging too (listening only, `0x510`, sent 10 times a second). **Hold**: the pages change by themselves every 5 s, until the next tap or swipe. The whole film plays
between the last page and the first, in either direction; a tap or swipe skips it.

**Speeds are the ones the dashboard shows** (`0x355` bytes 2-3, 1.12 x the real speed: 80 shown is 71 real), so they can
be compared with the dash. The sums use the real speed (`0x284`). Distances are real.

| Page | Shows |
|---|---|
| Range | The main page: km left carrying on like this, km left at a gentle steady speed (60 on the dash, or 50 or 40 when already slower) without heating, kWh used this trip and kWh left, kWh per 100 km |
| Speed | Graph of km left at each steady speed (dashboard km/h) with the present charge and heating; white dot = now, green = gently; dashed above 100, where there are few recordings |
| Power | kW for driving now and on average (green = charging back), all heating together (cabin heater, rear window demister) now and on average, km left |
| Heat | Average heating, share of the time on, times it came on, km gained without it, a bar for each half minute; how hard this drive is against the earlier ones |
| Pace | Best speed for this slope, with the furthest-going and quickest speeds |
| Trip | km, Wh per km, where the energy went, energy won back, use of each kilometre |
| Battery | Weakest cell under load, the power to stay under, usable kWh, charge, capacity |
| Logger | Wi-Fi, SD card, car, GPS, power, cloud, firmware version |

## How sure the figures are

Code: `firmware/leaf_range.h` (plain C++). Checked on the drives of 12-31 December 2026.

- **Power** is measured: battery power (every second) less heater (`0x510` x 1.2) and the other loads.
- **Heating** is the climate figure plus the demister's share of the 12 V loads (about 0.35 kW, from 3 half-minutes of
  recordings). Seat warmers: no signal known, still counted as "other" until a parked test shows them.
- **Distance left** is the plain best estimate, with no safety margin: the driver adds their own (Guillaume, 2 January
  2027). Formula and constants: `firmware/range_formula.h`, explained in `docs/reference/range-formula.md`, fixed in the
  firmware and reviewed about once a week against new drives. Typical miss 16 % on the recorded drives, against 72 % for
  the dash's own range. It doesn't foresee the weak cell giving in: on 31 December the turtle lamp came on with about 40 km
  showing. The amber warning and "Stay under" are for that.
- **The curve** is the same formula's steady-speed part, with the heating of the last 10 minutes. Its constants are
  fitted to this car's own recorded drives; only the part above 100 on the dash is mostly extrapolated.
- **Quickest speed** assumes 20 kW charging. No powerful fast charge is recorded yet. At 4 kW it would be about 65 km/h (real).
- **Slope** is from the car's acceleration sensor (`0x292`) less the change of speed, with its zero corrected by GPS
  height; `docs/reference/slope-speed.md` has the tests.
- **Stay under** comes from the weakest cell's voltage and an assumed 16 mV per kW, down to 3.1 V. Below 80 gids it is never more than
  20 kW: above that, cell 18 fell under 3.0 V in about half the recorded cases.
- The speed advice knows nothing about speed limits, traffic or where chargers are.

## How it is made

- `leaf_ui.h` the pages, `leaf_gfx.h` the drawing, `leaf_art.h` letters and logo (`tools/gen_screen_art.py`),
  `leaf_screen.h` film, touch and sending pictures to the screen. `tools/render_screens.sh` draws the pages on a PC.
- The film is decoded by Espressif's `esp_new_jpeg` (the decoder in the chip's ROM managed only 9-13 pictures a second).
- The film is `firmware/components/leaf_film/serendipity.bin`, 160 JPEGs at 20 a second (1.5 MB). To make it again
  (`npm pack three@0.170.0`, unpacked in THREE):
  `python3 tools/splash/shapes.py OUT/shapes.json; node tools/splash/film.js OUT THREE 20 3; python3 tools/splash/pack.py OUT 3 20 firmware/components/leaf_film/serendipity.bin`
- While the first film plays the SD card waits; car data collects in the 1 MB buffer and is written straight after.
