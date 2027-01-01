# What the logger asks the car for

The logger listens to everything on the car's CAN bus (OBD pins 6/14) and, on top of that, asks the control
units for data with **read-only** diagnostic requests. Code: `firmware/leaf_log.h` ("diagnostic poller");
the list of units comes from `data/leaf/ecus.json` via `tools/gen_units.py` → `firmware/leaf_units.h`.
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

## Plan per power-on

Starts once the car's CAN has been active for 15 s. One request at a time, at least 60 ms apart
(≤ 16 requests/s, a few % of the bus).

1. **Probe**: `21 01` to each of the 16 units, the VCM last. Any answer, even "not supported", means the unit
   is there. The VCM is also the gateway to the EV-CAN: on 18 Dec 2026 the battery (LBC) stopped answering
   right after the VCM had been asked. A silent unit (2 probes without an answer, or 5 timeouts in a row) is
   asked again every minute, after the VCM has been left alone for 6 s.
2. **Scan** (once per logger, `SCAN_VERSION`; only while standing still): per unit `1A 81`, KWP groups
   `21 01`…`21 FE`, then 544 UDS identifiers (`22 F180`…`F19F` and `22 1100`…`12FF`), skipping a protocol
   the unit refuses. Whatever returns data is remembered in flash (NVS "diag", up to 1500 items) and polled
   from then on. Progress is saved per unit, so a scan carries on at the next stop.
3. **Poll** each remembered item at its own interval:

| What | Interval |
|---|---|
| Battery group 1 (current, voltage, SOC, Ah) | 0.5 s |
| Battery groups 2 (96 cell voltages) and 4 (temperatures) | 5 s |
| Other battery groups | 30 s |
| Identification (`1A`), part numbers / VIN (`22 F18x`) | once per power-on |
| Everything else found by the scan | 10 s |
| Fault codes, every unit | 2 min |

When there are more items than time, the most overdue goes first, so everything slows down evenly.

The live state of the poller is in the status report: `/api/live` → `diag` (per unit: answers, timeouts,
refusals, items found, scan progress, last fault-code answer).

## Costs, and what could be cut

Nothing below is a problem on the free Cloudflare plan. These are the options to cut back if you want to:

| Item | Cost | Could be cut to |
|---|---|---|
| Battery group 1 every 0.5 s | Half of all requests; ~200 B/s more on the SD card and in uploads | 1–2 s (loses fast current/voltage detail) |
| The one-off scan (~5,000 requests per unit that answers) | Only while standing still; can take several stops; once per logger | Skip the UDS range for KWP-only units |
| 96 cell voltages per minute in the database | About half of each `minutes` row (~15 KB/min in total, ~1 MB per hour of driving; D1 free = 5 GB) | Store cells every 10 min |
| Broadcast signals from the open database (~180 keys) | Values from the AZE0 database; which ones are right: address-audit.md | Keep only the `this_car` keys |
| Raw files in R2 (~7 MB per hour of driving, 10 GB free) | Needed to re-decode later | Delete files older than a year |
| Decoder job (GitHub Actions every 30 min) | Free for a public repo, ~1 min per run | — |
