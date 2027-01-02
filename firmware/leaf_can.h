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
//   0x284 (20 ms)  speed: bytes 4-5 / 100 km/h (0.7 % under GPS)
//   0x355          bytes 2-3 / 100 km/h: the speed the dash shows, 1.12 x real (80 shown = 71 real); 65535 = no value
//   0x239 (20 ms)  byte 3, cruise buttons on the steering wheel: 0x20 none, 0x10 RES/+, 0x08 SET/-, 0x01 cruise on/off,
//                  0x00 no value. 0x551 byte 5 high half: 0 = cruise off. With cruise off the first two change the page.
//   0x625 byte 0 bit 0: rear window demister on
//   0x5BC          gids (energy left): top 10 bits of bytes 0-1, only when byte 5 bit 4 = 0; 1023 = no value
//   0x510 byte 2   high half: energy counter of the other 12 V loads, 0.02 Wh a count, wraps at 15. 0.34 kW on
//                  average both standing and driving, as battery power minus heater says when standing (0.37 kW).
//   0x292 (10 ms)  forward acceleration sensor: top 12 bits of bytes 0-1, (raw - 2028) x 0.01 m/s2; 4095 = no value.
//                  Less the change of speed it is the slope of the road (docs/reference/slope-speed.md).
#pragma once
#include <bitset>
#include <cmath>
#include "esphome/core/hal.h"

namespace leaf_can {

static uint32_t frames = 0, last_frame_ms = 0;
static std::bitset<2048> seen_std;
static uint32_t ids_seen = 0;
static float motor_rpm = NAN, motor_kw = NAN, climate_kw = NAN;
static float speed_kmh = NAN, gids = NAN, other_kw = NAN;
static float dash_kmh = NAN;   // as shown to the driver
static int8_t wheel = 0;       // pages to go: +1 RES/+ pressed, -1 SET/- pressed, cruise off; leaf_screen.h clears it
static uint8_t wheel_last_ = 0, cruise_ = 0xFF;
static uint32_t wheel_ms_ = 0;
static bool demist = false;
static float push_ms2 = NAN;   // 0x292, average of the last second
static int32_t push_sum_ = 0, push_n_ = 0;
static int other_last_ = -1;
static uint32_t other_sum_ = 0, other_ms_ = 0;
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
  if (id == 0x510 && n >= 4) {
    climate_kw = ((x[3] >> 1) & 0x3F) * 0.25f;
    int c = x[2] >> 4;
    if (other_last_ >= 0) other_sum_ += (c - other_last_) & 15;
    other_last_ = c;
  }
  if (id == 0x292 && n >= 2) {
    int raw = (x[0] << 4) | (x[1] >> 4);
    if (raw != 4095) { push_sum_ += raw - 2028; push_n_++; }
  }
  if (id == 0x284 && n >= 6) speed_kmh = ((x[4] << 8) | x[5]) / 100.0f;
  if (id == 0x625 && n >= 1) demist = x[0] & 1;
  if (id == 0x551 && n >= 6) cruise_ = x[5] >> 4;
  if (id == 0x239 && n >= 4 && x[3] != 0) {
    const uint8_t b = x[3];
    if (wheel_last_ == 0x20 && (b == 0x10 || b == 0x08) && cruise_ == 0 && last_frame_ms - wheel_ms_ > 300) {
      wheel = b == 0x10 ? 1 : -1;
      wheel_ms_ = last_frame_ms;
    }
    wheel_last_ = b;
  }
  if (id == 0x355 && n >= 4) {
    int v = (x[2] << 8) | x[3];
    dash_kmh = v == 0xFFFF ? NAN : v / 100.0f;
  }
  if (id == 0x5BC && n >= 6 && !(x[5] & 0x10)) {
    int g = (x[0] << 2) | (x[1] >> 6);
    if (g < 1000) gids = g;
  }
}

// once a second
static void tick() {
  uint32_t now = esphome::millis();
  if (rate_ms != 0) frames_per_s = (frames - rate_frames) * 1000.0f / (float) (now - rate_ms);
  rate_frames = frames;
  rate_ms = now;
  push_ms2 = push_n_ > 0 ? push_sum_ * 0.01f / push_n_ : NAN;
  push_sum_ = push_n_ = 0;
  if (now - other_ms_ >= 10000) {  // the other loads, averaged over 10 s
    other_kw = other_ms_ != 0 && other_last_ >= 0 ? other_sum_ * 72.0f / (float) (now - other_ms_) : NAN;  // 0.02 Wh = 72 W s
    other_sum_ = 0;
    other_ms_ = now;
  }
  if (now - last_frame_ms > 5000) {
    motor_rpm = motor_kw = climate_kw = speed_kmh = dash_kmh = other_kw = NAN;
    other_last_ = -1;
    wheel_last_ = 0;
    demist = false;
    cruise_ = 0xFF;
  }
}

static bool active() { return last_frame_ms != 0 && esphome::millis() - last_frame_ms < 5000; }

}  // namespace leaf_can
