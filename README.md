# Leaf Logger

Data logger for a 2016 Nissan Leaf (AZE0, 30 kWh) on an M5Stack CoreS3 SE (ESP32-S3), with firmware updates over Wi-Fi.

- Install page and firmware: <https://guillaumeds.github.io/S3ATOM_NissanLeaf/>
- Setup, first install from an Android phone, updates: [docs/SETUP.md](docs/SETUP.md)
- Firmware: [firmware/leaf-logger.yaml](firmware/leaf-logger.yaml) (ESPHome, built by GitHub Actions)

- Status site: <https://leaf.briefbudget.com> (Worker in [worker/](worker/))

## Phase 1: drive log (done)

Every Car-CAN frame (OBD pins 6/14) and a GPS fix once a second are written to the microSD card
(`/LEAF/L0000123.BIN`, 1 MB files, format in [firmware/leaf_logfmt.h](firmware/leaf_logfmt.h), ~3.7 bytes per
frame, about 25 MB per hour of driving). Whenever the logger has Wi-Fi it uploads the oldest file to
`leaf.briefbudget.com/api/log` (R2 bucket `leaf-logs`, indexed in D1 table `logs`), and deletes it from the card only
after the site confirms. An interrupted upload starts again from the oldest file. The screen's SD line shows
files and MB waiting, upload progress, or "synced".

- Battery data: the logger asks the battery controller (0x79B, read-only service 0x21 groups 1-6, like
  LeafSpy) for pack voltage/current, SOC/SOH/Ah, cell voltages and temperatures; the answers (0x7BB) are
  logged with everything else and shown raw under `sd.lbc` on the status report. Bus errors stop the requests.
- Card: FAT32 (a card the logger can't read, e.g. a new exFAT 64 GB card, is formatted FAT32 once).
- Files in the cloud: `GET /api/logs` (index), `GET /api/logs/<id>` (one file).
- Decode: `python3 tools/leaflog.py FILE --candump` (candump format for SavvyCAN / cantools),
  `--summary`, or no option for every record. Format test: `tools/test_logfmt.sh`.

Phase 2 (later): phone on the logger's Wi-Fi while driving; route planning with speed, range and chargers.
