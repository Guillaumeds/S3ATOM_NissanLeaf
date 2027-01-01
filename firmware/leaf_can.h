// CAN (Unit CAN U085 on Port A: G2 = CAN TX, G1 = CAN RX), Leaf Car-CAN through the CAB-10087
// (OBD 6/14), 500 kbit/s, listen-only for now: the logger never transmits or acknowledges.
// Counts frames and distinct IDs, and decodes what the screen needs. Each was checked on this car against a second
// source (docs/reference/address-audit.md):
//   0x176 (10 ms)  motor speed: bytes 2-3 big-endian, rpm; 65535 = no value
//   0x180 (10 ms)  motor torque: top 12 bits of bytes 2-3, signed, x0.305 Nm, negative = regenerating (also positive
//                  when driving backwards). Motor power = torque x speed. Not 0x260: that is a dash gauge, up to
//                  3.5 x the real power.
//   0x510 (100 ms) climate power (heater + air con, the high-voltage part only): byte 3 bits 1-6 x0.25 kW, the
//                  car's own estimate. The battery supplies about 1.2 x that.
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
  if (id == 0x176 && n >= 4) {
    int rpm = (x[2] << 8) | x[3];
    motor_rpm = rpm == 0xFFFF ? NAN : (float) rpm;
  }
  if (id == 0x180 && n >= 4) {
    int raw = (x[2] << 4) | (x[3] >> 4);
    if (raw & 0x800) raw -= 0x1000;
    motor_kw = raw * 0.305f * motor_rpm * (2.0f * 3.14159265f / 60000.0f);  // NaN without a speed
  }
  if (id == 0x510 && n >= 4) climate_kw = ((x[3] >> 1) & 0x3F) * 0.25f;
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
