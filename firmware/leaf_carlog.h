// Remembers the last car session in flash, so it survives unplugging: once a minute while CAN frames are
// coming in, a snapshot (every ID seen with its frame count and latest 8 data bytes, total frames, peak
// rate, GPS time) is saved. After the next start, wherever that is, the status report carries it as
// "last_car" until a new car session replaces it. A stand-in until logging to the SD card exists.
#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "esphome/core/hal.h"
#include "esphome/core/preferences.h"
#include "leaf_can.h"
#include "leaf_gps.h"

namespace leaf_carlog {

static const int SLOTS = 64;
static const uint32_t MAGIC = 0x1EAF0001;

struct Snap {
  uint32_t magic;
  uint32_t frames;
  float fps_max;
  uint32_t session_s;   // seconds between first and last frame of the session
  uint16_t n;           // slots used
  char utc[24];         // GPS time of the save ("" without a fix)
  uint16_t id[SLOTS];
  uint32_t cnt[SLOTS];
  uint8_t len[SLOTS];
  uint8_t data[SLOTS][8];
};

static Snap live_{}, last_{};   // live_ = this power-on's session, last_ = what was in flash at boot
static bool have_last_ = false;
static uint8_t slot_of_[2048];  // 0 = no slot, else slot + 1
static uint32_t first_ms_ = 0, saved_frames_ = 0;
static esphome::ESPPreferenceObject pref_;
static bool pref_ok_ = false;

static void setup() {
  pref_ = esphome::global_preferences->make_preference<Snap>(0x1EAFCA75, true);
  pref_ok_ = true;
  if (pref_.load(&last_) && last_.magic == MAGIC && last_.n <= SLOTS && last_.frames > 0) have_last_ = true;
  live_.magic = MAGIC;
}

// from the CAN on_frame trigger, after leaf_can::on_frame
static void on_frame(uint32_t id, const std::vector<uint8_t> &x) {
  if (first_ms_ == 0) first_ms_ = esphome::millis();
  live_.frames++;
  if (id >= 2048) return;
  int s = slot_of_[id];
  if (s == 0) {
    if (live_.n >= SLOTS) return;
    s = ++live_.n;
    slot_of_[id] = s;
    live_.id[s - 1] = id;
  }
  s--;
  live_.cnt[s]++;
  uint8_t l = x.size() < 8 ? x.size() : 8;
  live_.len[s] = l;
  memcpy(live_.data[s], x.data(), l);
}

// once a second
static void tick() {
  if (leaf_can::frames_per_s > live_.fps_max) live_.fps_max = leaf_can::frames_per_s;
  if (leaf_can::active()) {  // session time = GPS time of the last second with frames
    live_.session_s = (leaf_can::last_frame_ms - first_ms_) / 1000;
    snprintf(live_.utc, sizeof(live_.utc), "%s", leaf_gps::utc_text);
  }
  static uint32_t last_save = 0;
  uint32_t now = esphome::millis();
  if (!pref_ok_ || live_.frames == saved_frames_ || now - last_save < 60000) return;
  last_save = now;
  saved_frames_ = live_.frames;
  pref_.save(&live_);
  esphome::global_preferences->sync();
}

static void append_(std::string &s, const Snap &p) {
  char b[160];
  snprintf(b, sizeof(b), "{\"utc\":\"%s\",\"frames\":%u,\"fps_max\":%.0f,\"session_s\":%u,\"ids\":[",
           p.utc, (unsigned) p.frames, p.fps_max, (unsigned) p.session_s);
  s += b;
  for (int i = 0; i < p.n; i++) {
    snprintf(b, sizeof(b), "%s[\"%03X\",%u,\"", i ? "," : "", p.id[i], (unsigned) p.cnt[i]);
    s += b;
    for (int k = 0; k < p.len[i]; k++) {
      snprintf(b, sizeof(b), "%02X", p.data[i][k]);
      s += b;
    }
    s += "\"]";
  }
  s += "]}";
}

// "last_car":{...} or null, with the trailing comma the status JSON builder expects: this power-on's
// session if CAN frames have come in since the start, otherwise the one saved in flash
static void json(std::string &s) {
  s += "\"last_car\":";
  if (live_.frames > 0) append_(s, live_);
  else if (have_last_) append_(s, last_);
  else s += "null";
  s += ',';
}

}  // namespace leaf_carlog
