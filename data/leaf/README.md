# Leaf diagnostic database

Machine-readable, so the logger firmware and `tools/leafdiag.py` can say what is wrong where. Every entry has a
`source`; "confirmed" means checked on **this** car (2016 AZE0, 30 kWh; logger on OBD pins 6/14).

| File | What | Counts (2 Jan 2027) |
|---|---|---|
| `ecus.json` | Control units: diagnostic request/response CAN IDs, bus, protocol, known reads, how to read fault codes (and what never to send) | 17 units; all 16 with a response address answer on this car |
| `broadcast.json` | Every broadcast frame: Car-CAN from the open DBC merged with what this car sends and what we checked; EV-CAN-only frames for reference. Frames with warning/lamp signals are flagged | 68 Car-CAN frames (58 seen on this car, 14 flagged as warning-related), 15 EV-CAN-only |
| `this_car.json` | Decodes checked on this car (broadcast bytes and battery diagnostic answers); `tools/leafdb.py` uses them ahead of the open database | see the file |
| `seen_bits.json` | For each frame of this car, which bits ever changed in 539 recordings | 58 frames |
| `dtc.json` | Fault codes, meaning in our own words: TPMS per wheel, HV insulation, 12 V, network | 17 codes |
| `local/` (git-ignored) | Extra fault-code titles from open projects that took them from Nissan's service manual; we use them locally but don't republish. `tools/fetch_leaf_sources.sh` fills it (about 660 more codes, written for the 2018+ ZE1) | |

Rebuild `broadcast.json` and `docs/reference/signal-status.md` after editing `tools/signal_checks.py` (status and meaning
per signal) or the overlay in `tools/build_leaf_db.py`:

    python3 tools/build_leaf_db.py

Use:

    python3 tools/leafdiag.py LOG.BIN        # warning/lamp signals over time, tyre pressures + TPMS flags, any DTC answers
    python3 tools/leafdiag.py --dtc C1704     # look up a code
    python3 tools/leafdiag.py --ecus          # control units and their IDs
    python3 tools/leafdb.py show LOG.BIN      # every reading, per minute (what goes into the database)

The readings database built from all uploaded logs: `docs/reference/leaf-database.md`.

## What's confirmed on this car

Full check of every address on 1 January 2027, including the ones that are wrong:
`docs/reference/address-audit.md`.

- LBC (0x79B → 0x7BB) answers service 0x21 group reads through the gateway from OBD 6/14.
- 0x385 tyre pressures (byte 3 = front left as the car registers it) and TPMS warning flags (byte 0 bit 4, byte 1 bit 2
  set while the low-pressure warning was on, 17–18 Dec 2026; clear 0x0C/0x00 on 13 Dec).
- 0x510 climate power, 0x54B climate on/off, 0x625 light state.

## Not yet tested

- What most of the other units' `21 01` answers mean. All units answer on OBD 6/14 and give fault codes with UDS `19 02`.
- The signals that need a parked test: `docs/reference/address-audit.md`.

## Sources (licences)

- `third_party/leaf_can_bus_messages` — dalathegreat, GPL-3.0: DBC files, ECU address table.
- `third_party/ovms-vehicle_nissanleaf` — Open Vehicles OVMS3, MIT: working Leaf decoder and polls.
- `third_party/nissan-leaf-obd-manual` — Seth Fischer, CC-BY-4.0: OBD pinout, decoded 0x358/0x5B3/0x5C5.
- philipkocanda/canair (MIT code; fault titles from Nissan's 2019 service manual) — fetched locally only.
- lowdown1983/m2-oem-database (Nissan TPMS code numbers, citing Nissan service-manual DTC indexes) — facts cited.
- Looked at, not copied: davidkarnowski/Ha-Kake (AGPL-3.0, ships no code data on purpose), lincomatic/LeafCAN
  (GPL-3.0, display app, nothing needed), pbutterworth/nissan-leaf-obd-ble (no licence), LeafSpy (closed source).
