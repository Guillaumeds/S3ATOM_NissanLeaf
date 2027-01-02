# Notes for Claude

- Project: Nissan Leaf data logger. 2016, UK-built AZE0, 30 kWh battery (read from the car's plate 1 Jan 2027; earlier
  notes said 2010). Use AZE0 / 30 kWh sources, and trust decodes checked on this car (`docs/reference/address-audit.md`). Controller: M5Stack CoreS3 SE (ESP32-S3, 16 MB flash, quad PSRAM).
  Plan from the earlier research (route A): CoreS3 logs EV-CAN (OBD pins 12/13) + GPS + microSD and uploads over
  Wi-Fi; an AtomS3 + Unit Mini CAN listens to Car-CAN (OBD pins 6/14) and relays over ESP-NOW.
- Firmware is ESPHome (`firmware/leaf-logger.yaml`). It cannot be compiled from the Claude Code cloud sandbox
  reliably; let GitHub Actions compile it (every push builds; `main` also publishes to the `gh-pages` branch,
  served by GitHub Pages). `esphome config` (validation only) works locally.
- Pinned ESPHome version lives in the workflow (`ESPHOME_VERSION`), same as the biltong box.
- The device pulls OTA updates from `https://guillaumeds.github.io/S3ATOM_NissanLeaf/firmware/manifest.json`.
  Never commit secrets: the repo is public.
- The partition table (`esp32: partitions:`) is only written by a USB install. Don't change it: a Wi-Fi update
  can't apply it, and the owner's own laptop has no USB (first install was from an Android phone).
- Every update must keep Wi-Fi, `ota: http_request`, the `update:` entity and the 5-minute `check_update`
  working, or the device can only be recovered over USB.
- Same pattern as the biltong box (repo `Guillaumeds/AtomS3_BiltongBox`) and the oil monitor.
- Setup and first install: `docs/SETUP.md`. Parts, ports, Grove power: `docs/hardware.md`.
- Troubleshooting the car or the logger: start at `docs/reference/README.md` (warning lights, CAN signals confirmed on this car, hardware, manual links; `tools/fetch_manuals.sh` downloads the PDFs locally).
- Energy figures: battery current is LBC group 1 bytes 8-11 (bytes 2-5 read 37 % too high), motor power is 0x180 torque x
  0x176 speed (not 0x260). `status` reports from firmware 2026.12.18.64 and older have the old wrong values. See
  `docs/reference/address-audit.md`.
- What's wrong where: `data/leaf/` (control units + CAN IDs, broadcast frames, fault codes) and `python3 tools/leafdiag.py LOG.BIN`; open-source Leaf code in `third_party/`; `tools/fetch_leaf_sources.sh` adds ~660 local-only fault titles.
- Distance left: formula, accuracy and how to review it with new drives: `docs/reference/range-formula.md`, `tools/range/backtest.py`. The logger never adjusts it.
- What the logger asks the car and how often: `firmware/leaf_poll.h`, explained in `docs/reference/leaf-diag-polling.md`. After changing the poller run `tools/test_poll.sh`.
- Screen, touch, start-up film, and how sure the range and speed figures are: `docs/screen.md`. Preview pages on a PC with `tools/render_screens.sh` before pushing.
