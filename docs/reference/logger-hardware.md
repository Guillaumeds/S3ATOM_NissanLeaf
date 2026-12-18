# Logger hardware and how the firmware uses it

Wiring as built, cable colours and port pins: [../hardware.md](../hardware.md). This page is the quick
troubleshooting view plus the official documents.

## Parts

| Part | SKU | Official docs |
|---|---|---|
| M5Stack **CoreS3 SE** (ESP32-S3, 16 MB flash, 8 MB quad PSRAM, 2" 320×240 touch LCD, microSD, 54 × 54 × 15.5 mm, no battery, only Port A) | K128-SE | [docs](https://docs.m5stack.com/en/core/CoreS3-SE), [schematic](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/498/Sch_M5_CoreS3_SE_v1.0.pdf) |
| **Unit CAN**, isolated (CA-IS3050G transceiver), Grove on Port A: G2 = TX, G1 = RX | U085 | [docs](https://docs.m5stack.com/en/unit/can), [schematic](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/586/SCH_UNIT_ISOCAN_v1.1.pdf), [CA-IS3050G](https://m5stack.oss-cn-shenzhen.aliyuncs.com/resource/docs/datasheet/unit/CA-IS3050G.pdf) |
| **Unit GPS SMA** (AT6668 / ATGM336H), NMEA 115200 8N1, active antenna, on header pins 15/16 (G18/G17) | U190 | [docs](https://docs.m5stack.com/en/products/sku/U190), [CASIC protocol](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1173/CASIC_Multi-mode_Satellite_Navigation_Receiver_Protocol_Specification.pdf) |
| SparkFun **OBD-II to DB9** cable (DB9 cut off): orange = OBD 6 CAN-H, green = 14 CAN-L, brown = 4 GND; red = 16 permanent +12 V (taped) | CAB-10087 | [product page](https://www.sparkfun.com/products/10087) (its colour drawing does **not** match the cable we have; use ../hardware.md) |
| Base DIN (optional, 9–24 V input) | M132 | [docs](https://docs.m5stack.com/en/base/DIN%20BASE), [schematic](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/559/SCH_DinBase_V1.1.pdf) |

## How the firmware drives it (ESPHome, `firmware/leaf-logger.yaml`)

- **CAN:** own task on core 1 (`leaf_log.h`) using ESP-IDF's legacy TWAI driver (`driver/twai.h`), 500 kbit/s,
  rx queue 1024. Normal mode only so that the battery requests can be acknowledged; bus-off, error counters
  ≥ 96 or > 20 bus errors/s stop the requests and reinstall listen-only. ESP-IDF TWAI docs:
  https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/peripherals/twai.html
- **SD card:** on the LCD's SPI2 bus (CLK G36, MOSI G37, CS G4); MISO is G35, which is also the LCD D/C, so
  card and screen share the bus under a mutex. FAT32 (IDF has no exFAT; a 64 GB card is reformatted once).
  Files `/sd/LEAF/L0000123.BIN`, 1 MB each, format in `firmware/leaf_logfmt.h`, decoder `tools/leaflog.py`.
- **Upload:** to `https://leaf.briefbudget.com/api/log`; a file is deleted from the card only after the site
  confirms its size. Index: `/api/logs`, file: `/api/logs/<id>`, live status: `/api/live`.
- **Screen:** drawn every 250 ms; while the car is on, the bottom half shows heater power and its range cost.
- **Updates:** over Wi-Fi from GitHub Pages (manifest in CLAUDE.md); a USB install is only needed to change
  the partition table.

## Troubleshooting quick list

| Symptom | Look at |
|---|---|
| No upload | `/api/live` → `sd.pending_files`, `sd.error`, `net`, `rssi`; the logger needs the home or extender Wi-Fi (or the phone hotspot with the same name) |
| `lbc.stopped: true, why: "CAN bus errors"` | Battery polling stopped for this power-on; next power-on retries. Logging is unaffected |
| Tyre pressures all 0 | Normal just after power-on, until the wheels turn |
| GPS weak | Antenna position; status shows satellites, SNR, HDOP |
| CAN 0 frames | Car off, or the OBD cable/CAN unit plug; `can.fps` in `/api/live` |
