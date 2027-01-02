# What the logger asks the car for

The logger listens to everything on the car's CAN bus (OBD pins 6/14) and, on top of that, asks the control
units for data with **read-only** diagnostic requests. What is asked and when: `firmware/leaf_poll.h`; sending and
receiving: `firmware/leaf_log.h` ("diagnostic poller"). Test: `tools/test_poll.sh` runs that code against a simulated
car; give it the recorded files of one power-on to replay a real drive. The list of units comes from `data/leaf/ecus.json` via `tools/gen_units.py` → `firmware/leaf_units.h`.
Where the answers end up: `leaf-database.md`.

## Read-only, by construction

`send_req_()` refuses anything that isn't one of these:

| Request | Meaning |
|---|---|
| `21 xx` | KWP2000 read data by local identifier (group xx) |
| `22 hh ll` | UDS read data by identifier |
| `1A xx` | KWP2000 read ECU identification |
| `18 00 FF 00` | KWP2000 read fault codes |
| `19 02 FF` | UDS read fault codes |
| `30 00 00` | ISO-TP flow control (part of receiving a long answer) |

Never sent: session changes (10), security access (27), clearing codes (14), writes (2E, 3B),
actuator/routine control (2F, 31), resets (11). Writing to the car (climate, charging, actuator tests,
anything that drives) is not built and would need a deliberate change to that list.

Safety: brakes/ABS, airbag, steering and the approach-sound unit (VSP) are asked nothing while the motor turns.
Any sign of trouble on the bus (bus-off, error counters ≥ 96, > 20 bus errors in a second after a request)
stops all requests and goes back to listen-only; retry after 60 s, at most 3 times per power-on.

## When it asks

Decided only from what the car broadcasts itself (IDs below 0x700), never from answers to our own requests:

| Mode | How it is recognised | Requests a minute |
|---|---|---|
| **Off** | No broadcasts for 1 s, or `0x60D` byte 1 bits 1-2 = 0 (off) or 1 (accessory), and not charging | **None** |
| **Driving** | Car on, and the motor turned in the last 60 s (so a traffic light still counts) | about 117 |
| **Standing** | Car on, not moved for 60 s | about 40 |
| **Charging** | `0x510` byte 1 bits 0-2 = 1, 2 (AC) or 3 (CHAdeMO), also with the car off | about 43 |

The requests a minute come from replaying all recordings of December 2026 through the new code. Nothing is asked in
the first 15 s after the logger starts, or the first 5 s after the car is switched on. One request at a time, at least
60 ms apart, never more than 5 in a second once the units have been found (the first few seconds).

## What it asks, and how often

| What | Driving | Standing, charging |
|---|---|---|
| Battery `21 01`: current, voltage, SOC, Ah | 1 s | 10 s |
| Battery `21 02`: 96 cell voltages, always right after a `21 01` answer, so each set has its current | 5 s | 30 s |
| VCM `22` `12 62` heater and `12 61` air con power, for the screen (published by others, first asked January 2027) | 5 s | 10 s |
| Battery `21 04` temperatures, `21 03` highest and lowest cell, `21 05`, `21 06` | 60 s | 60 s |
| VCM `22` `11 03`, `11 28`, `11 46`, `11 4E`, `11 51`, `11 56`, `11 5D`, `12 03`, `12 05`, `12 34`, `12 36` | 60 s | 60 s |
| VCM `22` `12 48`: battery current, a second source (published by others, first asked January 2027) | 60 s | 60 s |
| Battery `21 61`: exact state of health (same) | 10 min | 10 min |
| Fault codes, every unit | 10 min | 10 min |

Brake pressure is not asked: the brake units are left alone while the car moves, and the car broadcasts it anyway
(`0x292` byte 6). In the December 2026 recordings that byte follows the braking force that regeneration doesn't explain
(correlation 0.79, zero when there is none).

Each unit is first asked `21 01` once, to see if it is there, the VCM last. The VCM is also the gateway to the EV-CAN:
on 18 Dec 2026 the battery (LBC) stopped answering right after the VCM had been asked. A unit that doesn't answer is
asked again after the VCM has been left alone for 6 s: the battery every minute, the others every 10 minutes. A read
that is refused three times in a row isn't asked again until the next power-on.

## Why these rates

Tested on 54 recorded drives (261 km) by leaving out readings. Typical error in the energy of a drive over 10 km:

| Battery power every | On its own | With the car's own dash power signal (`0x260`) filling the gaps |
|---|---|---|
| 1 s | 0.6 % | 0.2 % |
| 5 s | 3.5 % | 1.0 % |
| 10 s | 6 % | 1.7 % |
| 60 s (what OVMS asks) | 24 % | 3.7 % |

- Faster than 1 s adds little: the battery renews its voltage figure only about every 0.7 s.
- Cells every 5 s rather than every 60 s: at 60 s the deepest dip of the weakest cell seen on a drive was typically
  0.1 V too shallow.
- OVMS gets away with 60 s because it also hears battery current and voltage 100 times a second on the EV-CAN (`0x1DB`),
  which our cable doesn't connect.
- Charging power changes slowly: at 10 s the energy of the 31 Dec 2026 charge came out within about 2 %.

## Before January 2027

Until firmware 2027.01.01.75 the logger sent a median of 679 requests a minute, not the few per second intended:

- It scanned the units for anything they would answer, and started again at every power-on, because the scan never
  finished. The VCM answers about 150 questions, nearly all of unknown meaning, and each was then asked every 10 s.
- The selector unit (`79D`) was asked again at once, about 10 times a second, because two pieces of its long answer never
  arrive.
- It also asked in accessory mode, where the battery doesn't answer.

The scan is gone. What it found is in the recordings and in `community-addresses.md`. Fewer requests is also the safer
side: one forum poster with the factory tool's documentation says steady diagnostic requests have, in extremely rare
cases, put a Leaf into a fault state while driving, and that asking with the car off drains the 12 V battery
([posts 648-650](https://mynissanleaf.com/threads/leaf-canbus-decoding-open-discussion.4131/page-22)). Our recordings show
neither. Don't run LeafSpy while the logger is plugged in: both would ask at the same time.

The live state of the poller is in the status report: `/api/live` → `diag` (the mode, and per unit: answers, timeouts,
refusals, last fault-code answer).

## Costs, and what could be cut

Nothing below is a problem on the free Cloudflare plan. These are the options to cut back if you want to:

| Item | Cost | Could be cut to |
|---|---|---|
| 96 cell voltages per minute in the database | About half of each `minutes` row (~15 KB/min in total, ~1 MB per hour of driving; D1 free = 5 GB) | Store cells every 10 min |
| Broadcast signals from the open database (~180 keys) | Values from the AZE0 database; which ones are right: address-audit.md | Keep only the `this_car` keys |
| Raw files in R2 (~7 MB per hour of driving, 10 GB free) | Needed to re-decode later | Delete files older than a year |
| Decoder job (GitHub Actions every 30 min) | Free for a public repo, ~1 min per run | — |
