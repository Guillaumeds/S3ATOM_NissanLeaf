// CAN (Unit CAN U085 on Port A: G2 = CAN TX, G1 = CAN RX), Leaf Car-CAN through the CAB-10087
// (OBD 6/14), 500 kbit/s, listen-only for now: the logger never transmits or acknowledges.
// Counts frames and distinct IDs, and decodes two Car-CAN messages from the open Leaf database
// (dalathegreat/leaf_can_bus_messages, CAR-can_AZE0.dbc; the file is for 2013+ cars, so these are
// unconfirmed on the 2010 ZE0 until seen in this car):
//   0x176 (10 ms)  TmInputRevs_abs   bytes 2-3 big-endian, rpm  (reduction-gear input = motor shaft)
//   0x260 (20 ms)  PowerConsumptMotor 12 bits from byte 2 bit 7, x0.05 - 100, kW
//   0x510 (100 ms) climate power (heater + air con, the high-voltage part only): byte 3 low 7 bits x0.25 kW.
//                  Confirmed on this car 12 Dec 2026: heater on full read 18-22 (4.5-5.5 kW) while the
//                  battery controller measured 4.6-5.1 kW for the whole car, parked; 0 when off.
#pragma once
#include <bitset>
#include <cmath>
#include "esphome/core/hal.h"

namespace leaf_can {

static uint32_t frames = 0, last_frame_ms = 0;
static std::bitset<2048> seen_std;
static uint32_t ids_seen = 0;
static float motor_rpm = NAN, motor_kw = NAN, climate_kw = NAN;
static uint32_t rate_frames = 0, rate_ms = 0;
static float frames_per_s = 0;

// frames and last_frame_ms are set by the caller from the CAN task's own counters (leaf_log.h), which
// count every frame even if this copy for the screen drops some
static void on_frame(uint32_t id, const uint8_t *x, uint8_t n) {
  if (id < 2048 && !seen_std.test(id)) { seen_std.set(id); ids_seen++; }
  if (id == 0x176 && n >= 4) motor_rpm = (float) ((x[2] << 8) | x[3]);
  if (id == 0x260 && n >= 4) motor_kw = ((x[2] << 4) | (x[3] >> 4)) * 0.05f - 100.0f;
  if (id == 0x510 && n >= 4) climate_kw = (x[3] & 0x7F) * 0.25f;
}

// once a second
static void tick() {
  uint32_t now = esphome::millis();
  if (rate_ms != 0) frames_per_s = (frames - rate_frames) * 1000.0f / (float) (now - rate_ms);
  rate_frames = frames;
  rate_ms = now;
  if (now - last_frame_ms > 5000) { motor_rpm = NAN; motor_kw = NAN; climate_kw = NAN; }
}

static bool active() { return last_frame_ms != 0 && esphome::millis() - last_frame_ms < 5000; }

}  // namespace leaf_can
