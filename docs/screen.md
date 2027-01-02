# The logger's screen

At power-on the Serendipity film plays (8 s), then the pages. **Tap**: next page (during the film: skip it).
**Hold**: the pages change by themselves every 5 s; tap to stop on one. After the last page the film plays again.

| Page | Shows |
|---|---|
| Power | kW for driving now and on average (green = charging back), heater kW now and on average, distance left |
| Range | Cautious distance left at this speed and heater, the likely one, and what slower, faster or no heater would give |
| Pace | Best speed for this slope, with the furthest-going and quickest speeds |
| Trip | km, Wh per km, where the energy went, energy won back, use of each kilometre |
| Battery | Weakest cell under load, the power to stay under, usable kWh, charge, capacity |
| Logger | Wi-Fi, SD card, car, GPS, power, cloud, firmware version |

## How sure the figures are

Code: `firmware/leaf_range.h` (plain C++). Checked on the drives of 12-31 December 2026.

- **Power** is measured: battery power (every second) less heater (`0x510` x 1.2) and the other loads.
- **Distance left** is an estimate. On 12 drives of 10 km and more it was right on average, typically 24 % off, and 8
  in 10 checks fell between 0.70 and 1.87 x what the drive really gave. On 31 December it was 2.7 x too high early
  in the drive: the weak cell only shows under load. The big figure is therefore cautious,
  0.55 x the estimate; the estimate itself is shown as "likely". Early on 31 December even the cautious one was too high.
- **Energy per km** ahead was typically 16 % off. Above 90 km/h it is an extrapolation.
- **Quickest speed** assumes 20 kW charging. No powerful fast charge is recorded yet. At 4 kW it would be about 65 km/h.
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
