// Status report for the cloud site (leaf.briefbudget.com/api/ingest), sent every 30 s while on Wi-Fi.
// JSON built by hand: numbers that aren't known yet (NaN) go out as null.
#pragma once
#include <cmath>
#include <cstdio>
#include <string>
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "leaf_can.h"
#include "leaf_carlog.h"
#include "leaf_log.h"
#include "leaf_gps.h"

namespace leaf_status {

static uint32_t posts_ok = 0, posts_fail = 0;
// set by leaf_screen.h: pictures of the last film shown and their total, touch chip answering, taps, draw time
static int film_shown = -1, film_total = 0, touch_ok = -1, taps = 0, draw_ms = 0, push_ms = 0;
static int swipes = 0, flicks = 0, swipe_dx = 0;   // swipes, and how far the last one went (negative = to the left)

static void num_(std::string &s, const char *key, double v, int decimals) {
  char b[48];
  if (std::isnan(v)) snprintf(b, sizeof(b), "\"%s\":null,", key);
  else snprintf(b, sizeof(b), "\"%s\":%.*f,", key, decimals, v);
  s += b;
}

static void str_(std::string &s, const char *key, const char *v) {
  s += '"'; s += key; s += "\":\"";
  for (const char *p = v; *p; p++) {
    if (*p == '"' || *p == '\\') s += '\\';
    if ((unsigned char) *p >= 0x20) s += *p;
  }
  s += "\",";
}

static void end_(std::string &s, char close) {
  if (!s.empty() && s.back() == ',') s.back() = close;
  else s += close;
  s += ',';
}

static const char *reset_reason_() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "software (update or restart button)";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout (power dip)";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "reset button";
    default: return "other";
  }
}

static std::string json(const char *device, const char *fw, float rssi, bool w22 = false, bool w24 = false,
                        bool w26 = false, const char *ssid = "") {
  using namespace leaf_gps;
  std::string s;
  s.reserve(10000);
  s += '{';
  str_(s, "device", device);
  str_(s, "fw", fw);
  num_(s, "uptime_s", esphome::millis() / 1000.0, 0);
  num_(s, "rssi", rssi, 0);
  str_(s, "net", ssid);  // "extender" or "home" (not the network name: the status page is public)
  num_(s, "heap", heap_caps_get_free_size(MALLOC_CAP_INTERNAL), 0);
  num_(s, "psram_free", heap_caps_get_free_size(MALLOC_CAP_SPIRAM), 0);
  str_(s, "reset", reset_reason_());
  num_(s, "posts_ok", posts_ok, 0);
  num_(s, "posts_fail", posts_fail, 0);
  s += "\"screen\":{";
  num_(s, "film_shown", film_shown, 0);
  num_(s, "film_total", film_total, 0);
  num_(s, "touch_ok", touch_ok, 0);
  num_(s, "push_ms", push_ms, 0);
  num_(s, "taps", taps, 0);
  num_(s, "swipes", swipes, 0);
  num_(s, "flicks", flicks, 0);
  num_(s, "swipe_dx", swipe_dx, 0);
  num_(s, "draw_ms", draw_ms, 0);
  end_(s, '}');
  s += "\"wire_test\":{";
  s += w22 ? "\"h22\":true," : "\"h22\":false,";
  s += w24 ? "\"h24\":true," : "\"h24\":false,";
  s += w26 ? "\"h26\":true}," : "\"h26\":false},";

  bool fix = has_fix();
  s += "\"gps\":{";
  str_(s, "status", status());
  s += found ? "\"found\":true," : "\"found\":false,";
  s += fix ? "\"fix\":true," : "\"fix\":false,";
  num_(s, "rx_pin", found ? rx_pin : NAN, 0);
  num_(s, "baud", found ? baud : NAN, 0);
  num_(s, "sentences", sentences, 0);
  num_(s, "bad", bad_checksums, 0);
  num_(s, "sats", sats, 0);
  num_(s, "fix_quality", fix_quality, 0);
  num_(s, "hdop", hdop, 1);
  num_(s, "tracked", tracked, 0);
  num_(s, "snr_best4", snr_best4, 1);
  num_(s, "snr_avg10", snr_avg10, 1);
  num_(s, "strong30", strong30, 0);
  s += "\"snr\":[";
  for (int i = 0; i < tracked; i++) {
    char b[8];
    snprintf(b, sizeof(b), "%u,", (unsigned) snr_sorted[i]);
    s += b;
  }
  end_(s, ']');
  num_(s, "lat", fix ? lat : NAN, 6);
  num_(s, "lon", fix ? lon : NAN, 6);
  num_(s, "alt", fix ? alt_m : NAN, 1);
  num_(s, "speed", fix ? speed_kmh : NAN, 1);
  num_(s, "course", fix ? course_deg : NAN, 0);
  str_(s, "utc", utc_text);
  end_(s, '}');

  s += "\"can\":{";
  s += leaf_can::active() ? "\"active\":true," : "\"active\":false,";
  num_(s, "frames", leaf_can::frames, 0);
  num_(s, "fps", leaf_can::frames_per_s, 0);
  num_(s, "ids_seen", leaf_can::ids_seen, 0);
  num_(s, "rpm", leaf_can::motor_rpm, 0);
  num_(s, "kw", leaf_can::motor_kw, 2);
  num_(s, "climate_kw", leaf_can::climate_kw, 2);
  num_(s, "batt_kw", leaf_log::batt_fresh() ? (double) leaf_log::batt_kw : NAN, 2);
  auto recent = [](uint32_t t) { return t != 0 && esphome::millis() - t < 40000; };
  num_(s, "heater_kw", recent(leaf_log::heater_ms) ? (double) leaf_log::heater_kw : NAN, 2);
  num_(s, "ac_kw", recent(leaf_log::ac_ms) ? (double) leaf_log::ac_kw : NAN, 2);
  num_(s, "cell_min_mv", recent(leaf_log::cell_min_ms) ? (double) leaf_log::cell_min_mv : NAN, 0);
  num_(s, "cell_min_no", recent(leaf_log::cell_min_ms) ? (double) leaf_log::cell_min_no : NAN, 0);
  s += "\"ids\":[";
  int n = 0;
  for (int id = 0; id < 2048 && n < 300; id++)
    if (leaf_can::seen_std.test(id)) {
      char b[10];
      snprintf(b, sizeof(b), "\"%03X\",", id);
      s += b;
      n++;
    }
  end_(s, ']');
  end_(s, '}');
  leaf_carlog::json(s);
  leaf_log::json(s);
  end_(s, '}');
  s.pop_back();  // trailing comma after the outer object
  return s;
}

}  // namespace leaf_status
