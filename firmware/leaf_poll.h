// What the logger asks the car, and when. Plain C++ without ESP-IDF, so the plan can be tested on a PC against
// recorded drives (tools/test_poll.sh). leaf_log.h sends the requests; docs/reference/leaf-diag-polling.md explains
// the rates.
#pragma once
#include <cstdint>

namespace leaf_poll {

// OFF = ask nothing: the bus is quiet, or the car is off or in accessory mode and not charging.
enum Mode : uint8_t { OFF, CHARGING, STANDING, DRIVING };
static const char *const MODE_NAMES[] = {"off", "charging", "standing", "driving"};

static const uint32_t DRIVING_HOLD_MS = 60000;  // a traffic light still counts as driving
static const uint32_t SPREAD_MS = 500;          // between two slow reads, so they don't come in one burst

// What the car is doing, from its own broadcasts only. Answers to our requests (0x700 and up) don't count, so the
// logger's own traffic can never look like a car that is awake.
class Car {
 public:
  void frame(uint32_t ms, uint32_t id, const uint8_t *d, uint8_t dlc) {
    if (id >= 0x700) return;
    last_ms_ = ms;
    seen_ = true;
    if (id == 0x60D && dlc >= 2) {         // body computer: 0 off, 1 accessory, 2 starting, 3 on
      state_ = (d[1] >> 1) & 3;
      state_ms_ = ms;
    } else if (id == 0x510 && dlc >= 2) {  // charge mode: 1 or 2 normal (AC), 3 fast (CHAdeMO), 0 not charging
      charge_ = d[1] & 7;
      charge_ms_ = ms;
    } else if (id == 0x176 && dlc >= 4) {  // motor speed, 65535 = no value
      uint16_t rpm = (uint16_t) ((d[2] << 8) | d[3]);
      rpm_ = rpm == 0xFFFF ? 0 : rpm;
      if (rpm_ >= 30) { moved_ms_ = ms; moved_ = true; }
    }
  }

  Mode mode(uint32_t ms) const {
    if (!seen_ || ms - last_ms_ > 1000) return OFF;
    if (charge_ >= 1 && charge_ <= 3 && ms - charge_ms_ < 3000 && still()) return CHARGING;
    if (state_ < 2 || ms - state_ms_ > 3000) return OFF;
    return moved_ && ms - moved_ms_ < DRIVING_HOLD_MS ? DRIVING : STANDING;
  }

  bool still() const { return rpm_ < 30; }
  uint16_t rpm() const { return rpm_; }

 private:
  bool seen_{false}, moved_{false};
  uint32_t last_ms_{0}, state_ms_{0}, charge_ms_{0}, moved_ms_{0};
  uint8_t state_{0}, charge_{0};
  uint16_t rpm_{0};
};

struct Read {
  uint16_t req;             // the unit's request ID
  uint8_t svc;
  uint16_t ident;
  uint32_t driving, other;  // period in ms; other = standing still or charging
};

static const int POWER = 0, CELLS = 1;  // places in READS
// A read that is refused three times in a row isn't asked again until the next power-on (leaf_log.h).
static const Read READS[] = {
    {0x79B, 0x21, 0x01, 1000, 10000},   // battery: current, voltage, SOC, Ah
    {0x79B, 0x21, 0x02, 5000, 30000},   // battery: 96 cell voltages, always right after a POWER answer
    {0x797, 0x22, 0x1262, 5000, 10000},  // heater power, for the screen (never asked before 2027)
    {0x797, 0x22, 0x1261, 5000, 10000},  // air con power (same)
    {0x79B, 0x21, 0x04, 60000, 60000},  // battery: temperatures
    {0x79B, 0x21, 0x03, 60000, 60000},  // battery: highest and lowest cell
    {0x79B, 0x21, 0x05, 60000, 60000},
    {0x79B, 0x21, 0x06, 60000, 60000},  // battery: balancing
    {0x79B, 0x21, 0x61, 600000, 600000},  // battery: state of health and Hx, never asked before 2027
    {0x797, 0x22, 0x1103, 60000, 60000},  // VCM: 12 V
    {0x797, 0x22, 0x1128, 60000, 60000},  // motor torque asked for
    {0x797, 0x22, 0x1146, 60000, 60000},  // motor power
    {0x797, 0x22, 0x114E, 60000, 60000},  // charge mode
    {0x797, 0x22, 0x1151, 60000, 60000},  // climate power
    {0x797, 0x22, 0x1156, 60000, 60000},  // gear
    {0x797, 0x22, 0x115D, 60000, 60000},  // outside temperature
    {0x797, 0x22, 0x1203, 60000, 60000},
    {0x797, 0x22, 0x1205, 60000, 60000},
    {0x797, 0x22, 0x1234, 60000, 60000},  // plug
    {0x797, 0x22, 0x1236, 60000, 60000},  // charge power
    {0x797, 0x22, 0x1248, 60000, 60000},  // battery current, a second source (never asked before 2027)
};
static const int N_READS = sizeof(READS) / sizeof(READS[0]);

class Plan {
 public:
  // The read to send now, or -1. allowed(i) = its unit answers and may be asked.
  template<typename F> int next(uint32_t ms, Mode m, F allowed) const {
    if (m == OFF) return -1;
    // Cells go right after a power answer, so every set of cell voltages has the current that caused it.
    if (after_power_ && ms - power_ms_ < 300 && allowed(CELLS) && late_(CELLS, ms, m) >= -500) return CELLS;
    if (allowed(POWER) && late_(POWER, ms, m) >= 0) return POWER;
    if (!slow_ok(ms)) return -1;
    int best = -1;
    int32_t most = -1;
    for (int i = 1; i < N_READS; i++) {
      if (!allowed(i)) continue;
      int32_t late = late_(i, ms, m);
      if (i == CELLS) late -= (int32_t) period_(CELLS, m);  // on their own only if power isn't answering
      if (late >= 0 && late > most) { best = i; most = late; }
    }
    return best;
  }

  void sent(int i, uint32_t ms, Mode m) {
    after_power_ = false;
    // keep to the beat, so small delays don't add up to a slower rate
    uint32_t p = period_(i, m), d = ms - last_[i];
    last_[i] = asked_[i] && d < 2 * p && d + 500 >= p ? last_[i] + p : ms;
    asked_[i] = true;
    if (i != POWER && i != CELLS) slow_sent(ms);
  }

  void answered(int i, uint32_t ms) {
    after_power_ = i == POWER;
    power_ms_ = ms;
  }

  // also for fault codes, which leaf_log.h sends when next() has nothing
  bool slow_ok(uint32_t ms) const { return ms - slow_ms_ >= SPREAD_MS; }
  void slow_sent(uint32_t ms) { slow_ms_ = ms; }

 private:
  static uint32_t period_(int i, Mode m) { return m == DRIVING ? READS[i].driving : READS[i].other; }
  int32_t late_(int i, uint32_t ms, Mode m) const {
    return asked_[i] ? (int32_t) (ms - last_[i] - period_(i, m)) : 1000000;
  }
  uint32_t last_[N_READS]{};
  bool asked_[N_READS]{};
  bool after_power_{false};
  uint32_t power_ms_{0}, slow_ms_{0};
};

}  // namespace leaf_poll
