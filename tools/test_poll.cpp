// The logger's poller on a PC: the real code (firmware/leaf_poll.h and the "diagnostic poller" part of leaf_log.h,
// cut out by test_poll.sh) against a simulated car, or against the broadcasts of recorded drives.
//   test_poll                   self-test
//   test_poll FILE.BIN ...      replay recordings of one power-on: requests per minute in each mode, and the time of
//                               every battery power request on stdout ("P ms")
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// ---- stand-ins for the ESP32
static uint32_t now_ = 0;
namespace esphome { static uint32_t millis() { return now_; } }
#define ESP_LOGI(...)
#define ESP_LOGW(...)
#define portENTER_CRITICAL(x)
#define portEXIT_CRITICAL(x)
#define ESP_OK 0
struct twai_message_t { uint32_t identifier; uint8_t data_length_code; uint8_t data[8]; };
static void car_receives(const twai_message_t &m);
static int twai_transmit(twai_message_t *m, int) { car_receives(*m); return ESP_OK; }
#include "leaf_poll.h"
#include "leaf_units.h"
namespace leaf_log {
static const char *const TAG = "log";
static int mux_;
static void log_frame_(uint32_t, uint32_t, uint8_t, const uint8_t *) {}
static void twai_mode_(bool) {}
#include "poller_part.inc"
}
using namespace leaf_log;

// ---- simulated control units
struct Out { uint32_t ms, id; uint8_t d[8]; };
static std::vector<Out> out_;
static bool battery_silent = false;
struct Sent { uint32_t ms, req; uint8_t svc; uint16_t ident; leaf_poll::Mode mode; };
static std::vector<Sent> sent_;
static std::vector<uint8_t> long_;
static uint32_t long_id_ = 0;
static bool drop_ = false;

static void reply(uint32_t delay, uint32_t id, std::vector<uint8_t> v) { Out o{now_ + delay, id, {}}; memcpy(o.d, v.data(), v.size()); out_.push_back(o); }

static void car_receives(const twai_message_t &m) {
  const uint8_t *d = m.data;
  uint32_t rsp = 0;
  for (auto &u : leaf_units::UNITS) if (u.req == m.identifier) rsp = u.rsp;
  assert(rsp);
  if (d[0] == 0x30) {  // flow control: the rest of the long answer, 1 frame per 10 ms
    uint32_t at = 2;
    for (size_t p = 6, sn = 1; p < long_.size(); p += 7, sn++, at += 10) {
      std::vector<uint8_t> f{(uint8_t) (0x20 | (sn & 15))};
      for (size_t k = 0; k < 7; k++) f.push_back(p + k < long_.size() ? long_[p + k] : 0xFF);
      if (!(drop_ && sn == 1)) reply(at, long_id_, f);
    }
    return;
  }
  uint16_t ident = d[1] == 0x22 ? d[2] << 8 | d[3] : d[2];
  sent_.push_back({now_, m.identifier, d[1], ident, (leaf_poll::Mode) (uint8_t) car_mode});
  if (m.identifier == 0x79B && battery_silent) return;
  size_t n = 0;
  if (m.identifier == 0x79B && d[1] == 0x21) n = ident == 1 ? 43 : ident == 2 ? 198 : ident == 0x61 ? 0 : 16;
  if (m.identifier == 0x79D && d[1] == 0x21) n = 80;
  if (m.identifier == 0x79B && ident == 0x61) { reply(5, rsp, {3, 0x7F, d[1], 0x12}); return; }  // refuses
  if (n) {
    long_.assign(n, 0);
    long_[0] = d[1] + 0x40; long_[1] = d[2];
    if (ident == 1) { long_[8] = long_[9] = 0xFF; long_[10] = 0xB0; long_[20] = 0x8C; long_[21] = 0xA0;
      long_[31] = 0x0A; long_[35] = 7; long_[36] = 0x29; long_[37] = 0x34; }  // -20 A, 360 V
    if (ident == 2 && d[1] == 0x21) for (int k = 0; k < 96; k++) {  // cell 18 lowest
      int mv = k == 17 ? 3400 : 3700;
      long_[2 + 2 * k] = mv >> 8; long_[3 + 2 * k] = mv & 255;
    }
    long_id_ = rsp;
    drop_ = m.identifier == 0x79D;  // the selector unit's second frame never arrives on this car
    std::vector<uint8_t> f{(uint8_t) (0x10 | n >> 8), (uint8_t) n};
    for (int k = 0; k < 6; k++) f.push_back(long_[k]);
    reply(5, rsp, f);
    return;
  }
  reply(5, rsp, {4, (uint8_t) (d[1] + 0x40), d[2], d[3], 10});
}

// one step of can_task_: a frame if there is one, then the poller
static void step(const Out *bc) {
  if (bc) car_.frame(now_, bc->id, bc->d, 8);
  for (size_t i = 0; i < out_.size();)
    if (out_[i].ms <= now_) { Out o = out_[i]; out_.erase(out_.begin() + i); car_.frame(now_, o.id, o.d, 8); if (cur_ecu_ >= 0) poll_rx_(now_, o.id, o.d, 8); }
    else i++;
  poll_tick_(now_);
}

static void reset() {
  now_ = 0; car_ = leaf_poll::Car(); plan_ = leaf_poll::Plan(); memset(read_neg_, 0, sizeof(read_neg_));
  car_mode = leaf_poll::OFF; mode_on_ms_ = poll_next_ms_ = gw_rest_until_ = 0; cur_ecu_ = cur_read_ = -1;
  out_.clear(); sent_.clear(); battery_silent = false; poll_on = true;
  diag_init_();
}

// the car's broadcasts for `s` seconds: state, charge mode, motor speed
static void run(int s, int state, int charge, int rpm) {
  for (uint32_t end = now_ + s * 1000; now_ < end; now_ += 2) {
    Out b{now_, 0, {}};
    bool any = state >= 0 && now_ % 10 == 0;
    if (any) {
      int k = now_ / 10 % 10;
      if (k == 0) { b.id = 0x60D; b.d[1] = state << 1; }
      else if (k == 1) { b.id = 0x510; b.d[1] = 0x28 | charge; }
      else { b.id = 0x176; b.d[2] = rpm >> 8; b.d[3] = rpm & 255; }
    }
    step(any ? &b : nullptr);
  }
}
static int count(uint32_t from, uint32_t to, uint32_t req = 0, int svc = 0, int ident = -1) {
  int n = 0;
  for (auto &s : sent_) n += s.ms >= from && s.ms < to && (!req || s.req == req) && (!svc || s.svc == svc) && (ident < 0 || s.ident == ident);
  return n;
}
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static void self_test() {
  uint32_t t;
  // driving: power every second, cells every 5 s right after a power answer, the rest once a minute
  reset(); run(60, 3, 0, 3000); t = now_; run(600, 3, 0, 3000);
  CHECK(car_mode == leaf_poll::DRIVING);
  int p = count(t, now_, 0x79B, 0x21, 1), c = count(t, now_, 0x79B, 0x21, 2);
  printf("driving: %.1f requests/min, power %d and cells %d in 10 min\n", count(t, now_) / 10.0, p, c);
  CHECK(p >= 595 && p <= 605); CHECK(c >= 118 && c <= 122);
  uint32_t last_p = 0;
  for (auto &x : sent_) {
    if (x.req == 0x79B && x.svc == 0x21 && x.ident == 1) last_p = x.ms;
    if (x.req == 0x79B && x.svc == 0x21 && x.ident == 2 && x.ms >= t) CHECK(x.ms - last_p < 450);
  }
  for (int id : {3, 4, 5, 6}) { int n = count(t, now_, 0x79B, 0x21, id); CHECK(n >= 9 && n <= 11); }
  CHECK(count(t, now_) < 1250);
  for (int id : {0x1261, 0x1262}) { int n = count(t, now_, 0x797, 0x22, id); CHECK(n >= 118 && n <= 122); }
  CHECK(count(0, now_, 0x79B, 0x21, 0x61) == 3 || count(0, now_, 0x79B, 0x21, 0x61) == 2);  // refused, every 10 min
  CHECK(count(t, now_, 0x752) == 0 && count(t, now_, 0x740) == 0);  // airbag, brakes: nothing while moving
  CHECK(batt_fresh() && fabsf(batt_kw - 7.2f) < 0.05f && batt_v == 360.0f);
  CHECK(fabsf(soc_pct - 65.536f) < 0.001f && fabsf(cap_ah - 46.93f) < 0.01f);
  CHECK(cell_min_mv == 3400 && cell_min_no == 18 && fabsf(cell_min_kw - 7.2f) < 0.05f);
  CHECK(heater_kw == 2.5f && ac_kw == 0.5f);
  {  // never more than 5 requests in any second
    size_t a = 0;
    for (size_t i = 0; i < sent_.size(); i++) if (sent_[i].ms >= t) {
      while (sent_[i].ms - sent_[a].ms >= 1000) a++;
      CHECK(i - a + 1 <= 5);
    }
  }
  // a traffic light still counts as driving, a longer stop doesn't
  t = now_; run(50, 3, 0, 0); CHECK(count(t, now_, 0x79B, 0x21, 1) >= 48);
  run(30, 3, 0, 0); t = now_; run(300, 3, 0, 0);
  CHECK(car_mode == leaf_poll::STANDING);
  printf("standing: %.1f requests/min\n", count(t, now_) / 5.0);
  p = count(t, now_, 0x79B, 0x21, 1); c = count(t, now_, 0x79B, 0x21, 2);
  CHECK(p >= 29 && p <= 31); CHECK(c >= 9 && c <= 11); CHECK(batt_fresh());
  t = now_; run(3, 3, 0, 500); CHECK(count(t, now_, 0x79B, 0x21, 1) >= 2);  // off again: fast at once
  // accessory mode, off, and off with the bus still talking: nothing
  for (int st : {1, 0, -1}) { run(4, st, 0, 65535); t = now_; run(300, st, 0, 65535); CHECK(count(t, now_) == 0); }
  // charging with the car off
  run(10, 0, 2, 65535); t = now_; run(600, 0, 2, 65535);
  CHECK(car_mode == leaf_poll::CHARGING);
  printf("charging: %.1f requests/min\n", count(t, now_) / 10.0);
  p = count(t, now_, 0x79B, 0x21, 1); CHECK(p >= 59 && p <= 61);
  run(3, 0, 0, 65535); t = now_; run(120, 0, 0, 65535); CHECK(count(t, now_) == 0);  // done charging
  // the selector unit's broken answer isn't asked for again and again
  CHECK(count(0, now_, 0x79D, 0x21) == 1);
  // our own traffic never looks like a car that is awake
  reset(); for (; now_ < 60000; now_ += 2) { Out b{now_, 0x7BB, {3, 0x61, 1}}; step(&b); } CHECK(sent_.empty());
  // a silent battery: asked once a minute, and back to normal when it answers
  reset(); battery_silent = true; run(60, 3, 0, 3000); t = now_; run(600, 3, 0, 3000);
  int s = count(t, now_, 0x79B); CHECK(s >= 8 && s <= 12);
  battery_silent = false; run(75, 3, 0, 3000); t = now_; run(60, 3, 0, 3000); CHECK(count(t, now_, 0x79B, 0x21, 1) >= 58);
  puts("poller: ok");
}

static uint32_t rd(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t) p[3] << 24; }
static void replay(int n, char **files) {
  reset();
  std::map<int, double> dur; std::map<int, int> cnt;
  for (int a = 0; a < n; a++) {
    std::vector<uint8_t> b; uint8_t buf[65536]; size_t k; FILE *f = fopen(files[a], "rb"); assert(f);
    while ((k = fread(buf, 1, sizeof(buf), f)) > 0) b.insert(b.end(), buf, buf + k);
    fclose(f);
    size_t p = 32, e = b.size(); uint32_t t = rd(&b[12]), ids[256]; uint8_t dl[256], pr[256][8]; int ne = 0;
    if (a == 0) now_ = t;
    while (p + 16 < e) {
      uint8_t h = b[p++];
      if (h < 0xF0) {
        uint8_t m = b[p++]; for (int i = 0; i < dl[h]; i++) if (m >> i & 1) pr[h][i] = b[p++];
        for (; now_ < t; now_++) { step(nullptr); dur[car_mode] += 1; }
        if (ids[h] < 0x700) car_.frame(t, ids[h], pr[h], dl[h]);
      } else if (h == 0xF0) t++; else if (h == 0xF1) t += b[p++]; else if (h == 0xF2) { t = rd(&b[p]); p += 4; }
      else if (h == 0xF3) { ids[ne] = rd(&b[p]); dl[ne] = std::min<int>(8, b[p + 4]); memset(pr[ne++], 0, 8); p += 5; }
      else if (h == 0xF4) p += 1 + b[p]; else if (h == 0xF5) p += 8; else if (h == 0xF6) p += 4; else break;
    }
  }
  for (auto &s : sent_) { cnt[s.mode]++; if (s.req == 0x79B && s.svc == 0x21 && s.ident == 1) printf("P %u\n", s.ms); }
  for (auto &d : dur) printf("M %s %.0f %d\n", leaf_poll::MODE_NAMES[d.first], d.second / 1000, cnt[d.first]);
}

int main(int c, char **v) { if (c > 1) replay(c - 1, v + 1); else self_test(); }
