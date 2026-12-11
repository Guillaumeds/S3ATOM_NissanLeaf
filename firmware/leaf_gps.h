// GPS (Unit GPS SMA, AT6668) on the M5-Bus header's middle column: pins 15 (G18) and 16 (G17).
// Which of the two the GPS's TX is on isn't known for sure (docs/hardware.md), so nothing is driven
// until it is found: UART2 listens on one pin at a time (the other stays a plain input) for valid NMEA,
// trying G18 then G17, at 115200 (the unit's default) then 9600. Once found, the other pin becomes TX.
// NMEA parsing: GGA (fix, satellites, HDOP, altitude) and RMC (position, speed, course, date/time).
// Call leaf_gps::poll() often (every 50 ms is plenty: the UART buffer holds 4 KB, ~0.35 s at 115200).
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace leaf_gps {

static const char *const TAG = "gps";
static const uart_port_t PORT = UART_NUM_2;
static const int CAND_PIN[2] = {18, 17};     // header pin 15 = G18, pin 16 = G17
static const int CAND_BAUD[2] = {115200, 9600};
static const uint32_t PROBE_MS = 3000;

// ---- state shown on the status page
static int rx_pin = -1, tx_pin = -1, baud = 0;
static float lat = NAN, lon = NAN, alt_m = NAN, speed_kmh = NAN, course_deg = NAN, hdop = NAN;
static int sats = 0, fix_quality = 0;        // GGA fix quality: 0 none, 1 GPS, 2 DGPS, ...
static uint32_t last_fix_ms = 0, sentences = 0, bad_checksums = 0;
static char utc_text[24] = "";               // "2026-12-11 12:34:56" from RMC
static uint32_t rmc_unix = 0, rmc_ms = 0;    // the same as UTC seconds, and millis() when it came in

// ---- signal strength, from GSV (satellites in view): one entry per constellation + satellite number,
// keeping the strongest signal (the AT6668 is dual-band, so a satellite can be listed once per band).
// Entries not refreshed for 4 s drop out.
struct Sat { uint16_t talker; uint16_t prn; uint8_t snr; uint32_t ms; };
static const int MAX_SATS = 64;
static Sat sat_table[MAX_SATS];
static int sat_count = 0;
static int tracked = 0;          // satellites with a signal (C/N0 > 0)
static float snr_best4 = NAN;    // mean C/N0 of the 4 strongest, dB-Hz
static uint8_t snr_sorted[MAX_SATS];  // strongest first, `tracked` of them
static float snr_avg10 = NAN;    // snr_best4 averaged over the last 10 s: the steady number to write down
static int strong30 = 0;         // satellites at 30 dB-Hz or better
static float hist10_[10];
static int hist_n_ = 0, hist_i_ = 0;

// ---- internals
static bool driver_ok = false, found = false;
static int probe_step = 0, probe_good = 0;
static uint32_t probe_start = 0;
static char line[128];
static int line_len = 0;

static bool driver_init_() {
  uart_config_t cfg = {};
  cfg.baud_rate = CAND_BAUD[0];
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;
  if (uart_driver_install(PORT, 4096, 0, 0, nullptr, 0) != ESP_OK) return false;
  if (uart_param_config(PORT, &cfg) != ESP_OK) return false;
  for (int p : CAND_PIN) {  // both candidates: plain inputs, nothing driven
    gpio_reset_pin((gpio_num_t) p);
    gpio_set_direction((gpio_num_t) p, GPIO_MODE_INPUT);
  }
  return true;
}

static void start_probe_() {
  int pin = CAND_PIN[probe_step % 2], b = CAND_BAUD[(probe_step / 2) % 2];
  uart_set_baudrate(PORT, b);
  uart_set_pin(PORT, UART_PIN_NO_CHANGE, pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  uart_flush_input(PORT);
  rx_pin = pin;
  baud = b;
  probe_good = 0;
  line_len = 0;
  probe_start = esphome::millis();
}

static bool checksum_ok_(const char *s, int n) {
  // s = "$....*HH"
  const char *star = (const char *) memchr(s, '*', n);
  if (star == nullptr || star - s + 3 > n) return false;
  uint8_t c = 0;
  for (const char *p = s + 1; p < star; p++) c ^= (uint8_t) *p;
  return c == (uint8_t) strtol(star + 1, nullptr, 16);
}

static double nmea_deg_(const char *v, const char *hemi) {
  if (*v == '\0') return NAN;
  double raw = atof(v);
  int deg = (int) (raw / 100);
  double d = deg + (raw - deg * 100) / 60.0;
  return (*hemi == 'S' || *hemi == 'W') ? -d : d;
}

static void parse_(char *s) {
  // split "$GNGGA,a,b,...*HH" in place; empty fields stay as ""
  char *f[24];
  int n = 0;
  char *star = strchr(s, '*');
  if (star) *star = '\0';
  f[n++] = s + 1;
  for (char *p = s + 1; *p && n < 24; p++)
    if (*p == ',') { *p = '\0'; f[n++] = p + 1; }
  if (strlen(f[0]) < 5) return;
  const char *type = f[0] + strlen(f[0]) - 3;
  if (strcmp(type, "GGA") == 0 && n >= 10) {
    fix_quality = atoi(f[6]);
    sats = atoi(f[7]);
    hdop = *f[8] ? atof(f[8]) : NAN;
    alt_m = *f[9] ? atof(f[9]) : NAN;
    if (fix_quality > 0) {
      lat = nmea_deg_(f[2], f[3]);
      lon = nmea_deg_(f[4], f[5]);
      last_fix_ms = esphome::millis();
    }
  } else if (strcmp(type, "GSV") == 0 && n >= 8) {
    uint16_t talker = ((uint8_t) f[0][0] << 8) | (uint8_t) f[0][1];
    uint32_t now = esphome::millis();
    for (int j = 0; 7 + 4 * j < n; j++) {
      if (*f[4 + 4 * j] == '\0' || *f[7 + 4 * j] == '\0') continue;
      uint16_t prn = (uint16_t) atoi(f[4 + 4 * j]);
      int snr = atoi(f[7 + 4 * j]);
      if (snr <= 0 || snr > 99) continue;
      int k = 0;
      while (k < sat_count && !(sat_table[k].talker == talker && sat_table[k].prn == prn)) k++;
      if (k == sat_count) {
        if (sat_count == MAX_SATS) continue;
        sat_count++;
        sat_table[k] = {talker, prn, 0, 0};
      }
      // same satellite on a second band within the same second: keep the stronger one
      if (now - sat_table[k].ms > 500 || snr > sat_table[k].snr) sat_table[k].snr = (uint8_t) snr;
      sat_table[k].ms = now;
    }
  } else if (strcmp(type, "RMC") == 0 && n >= 10) {
    bool valid = f[2][0] == 'A';
    if (valid) {
      lat = nmea_deg_(f[3], f[4]);
      lon = nmea_deg_(f[5], f[6]);
      speed_kmh = *f[7] ? atof(f[7]) * 1.852f : NAN;
      course_deg = *f[8] ? atof(f[8]) : NAN;
      last_fix_ms = esphome::millis();
    }
    if (strlen(f[1]) >= 6 && strlen(f[9]) == 6)
    {
      snprintf(utc_text, sizeof(utc_text), "20%.2s-%.2s-%.2s %.2s:%.2s:%.2s", f[9] + 4, f[9] + 2, f[9], f[1],
               f[1] + 2, f[1] + 4);
      auto two = [](const char *p) { return (p[0] - '0') * 10 + (p[1] - '0'); };
      int y = 2000 + two(f[9] + 4), mo = two(f[9] + 2), d = two(f[9]);
      int hh = two(f[1]), mi = two(f[1] + 2), ss = two(f[1] + 4);
      // days since 1970-01-01 (H. Hinnant's days_from_civil); the GPS sends 0 or junk before it knows the date
      if (y >= 2024 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31 && hh < 24 && mi < 60 && ss < 61) {
        int yy = y - (mo <= 2);
        int era = yy / 400, yoe = yy - era * 400;
        int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        long days = (long) era * 146097 + doe - 719468;
        rmc_unix = (uint32_t) (days * 86400L + hh * 3600 + mi * 60 + ss);
        rmc_ms = esphome::millis();
      }
    }
  }
}

static void feed_(const uint8_t *buf, int len) {
  for (int i = 0; i < len; i++) {
    char c = (char) buf[i];
    if (c == '$') line_len = 0;
    if (c == '\r' || c == '\n') {
      if (line_len > 6 && line[0] == '$') {
        line[line_len] = '\0';
        if (checksum_ok_(line, line_len)) {
          sentences++;
          if (!found) probe_good++;
          else parse_(line);
        } else {
          bad_checksums++;
        }
      }
      line_len = 0;
      continue;
    }
    if (line_len < (int) sizeof(line) - 1) line[line_len++] = c;
    else line_len = 0;
  }
}

static void poll() {
  if (!driver_ok) {
    driver_ok = driver_init_();
    if (!driver_ok) { ESP_LOGE(TAG, "UART driver install failed"); return; }
    start_probe_();
    ESP_LOGI(TAG, "Looking for the GPS on G%d at %d baud", rx_pin, baud);
  }
  uint8_t buf[256];
  int len;
  while ((len = uart_read_bytes(PORT, buf, sizeof(buf), 0)) > 0) feed_(buf, len);

  if (!found) {
    if (probe_good >= 2) {
      found = true;
      tx_pin = (rx_pin == CAND_PIN[0]) ? CAND_PIN[1] : CAND_PIN[0];
      uart_set_pin(PORT, tx_pin, rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
      ESP_LOGW(TAG, "GPS found: its TX on G%d (header pin %d), our TX on G%d, %d baud", rx_pin,
               rx_pin == 18 ? 15 : 16, tx_pin, baud);
    } else if (esphome::millis() - probe_start > PROBE_MS) {
      probe_step = (probe_step + 1) % 4;
      start_probe_();
      if (probe_step == 0) ESP_LOGW(TAG, "No GPS data on G18 or G17 yet (wiring? power?), still looking");
    }
  }
}

// Drop stale satellites and recompute the strength figures. Call about once a second.
static void update_signal() {
  uint32_t now = esphome::millis();
  int w = 0;
  for (int k = 0; k < sat_count; k++)
    if (now - sat_table[k].ms < 4000) sat_table[w++] = sat_table[k];
  sat_count = w;
  tracked = 0;
  for (int k = 0; k < sat_count; k++) snr_sorted[tracked++] = sat_table[k].snr;
  // insertion sort, strongest first (at most 64)
  for (int i = 1; i < tracked; i++) {
    uint8_t v = snr_sorted[i];
    int j = i - 1;
    while (j >= 0 && snr_sorted[j] < v) { snr_sorted[j + 1] = snr_sorted[j]; j--; }
    snr_sorted[j + 1] = v;
  }
  strong30 = 0;
  for (int i = 0; i < tracked; i++) if (snr_sorted[i] >= 30) strong30++;
  if (tracked == 0) {
    snr_best4 = NAN;
  } else {
    int m = tracked < 4 ? tracked : 4;
    float sum = 0;
    for (int i = 0; i < m; i++) sum += snr_sorted[i];
    snr_best4 = sum / m;
  }
  // 10 s running mean (no signal counts as 0, so moving the antenna into a dead spot pulls it down)
  hist10_[hist_i_] = std::isnan(snr_best4) ? 0.0f : snr_best4;
  hist_i_ = (hist_i_ + 1) % 10;
  if (hist_n_ < 10) hist_n_++;
  float t = 0;
  for (int i = 0; i < hist_n_; i++) t += hist10_[i];
  snr_avg10 = t / hist_n_;
}

// 0 = none, 1 = weak, 2 = fair, 3 = good. Needs 4 satellites with a signal to be better than weak.
static int signal_rating() {
  if (tracked == 0 || std::isnan(snr_best4)) return 0;
  if (tracked < 4 || snr_best4 < 30) return 1;
  if (snr_best4 < 35) return 2;
  return 3;
}

static bool has_fix() { return found && last_fix_ms != 0 && esphome::millis() - last_fix_ms < 5000; }

static const char *status() {
  static char s[96];
  if (!driver_ok) return "starting";
  if (!found) return "looking for the GPS on header pins 15/16";
  if (!has_fix())
    snprintf(s, sizeof(s), "no fix yet, %d satellites (GPS TX on G%d)", sats, rx_pin);
  else
    snprintf(s, sizeof(s), "fix, %d satellites, HDOP %.1f", sats, hdop);
  return s;
}

}  // namespace leaf_gps
