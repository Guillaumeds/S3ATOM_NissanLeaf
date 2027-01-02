// Drive log: every Car-CAN frame plus GPS once a second, written to the microSD card, uploaded to
// leaf.briefbudget.com when there is Wi-Fi. A file is deleted from the card only after the site has
// confirmed it stored that file; an interrupted upload starts again from the oldest file.
//
// Three tasks, so a slow screen, Wi-Fi or card never loses CAN frames:
//   can_task_     owns the CAN controller (500 kbit/s, Port A: G2 TX, G1 RX), asks
//                 the car's control units for their data (read-only, see "diagnostic poller"). Encodes each
//                 frame (leaf_logfmt.h) into a 1 MB buffer in PSRAM and hands it to the main loop for the
//                 screen and status page (leaf_can, leaf_carlog). A file ("segment") starts with the first
//                 frame, ends after 1 MB or 10 s without frames (car off).
//   writer_task_  buffer -> card, /sd/LEAF/L0000123.BIN, synced every 2 s (a power cut loses at most that).
//   upload_task_  oldest closed file -> POST /api/log, delete after {"ok":true} with the right size.
//
// The card shares the screen's SPI bus (SPI2: CLK G36, MOSI G37) with CS G4, and its MISO is G35, which is
// also the screen's D/C line. So the card is only used under lock(): G35 becomes an input for the card's
// data, and the screen waits (the main loop draws only when the lock is free).
// FAT32 only (ESP-IDF has no exFAT): a card the logger can't read (a new 64 GB card comes as exFAT) is
// formatted FAT32 once, erasing it.
#pragma once
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <new>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/twai.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_random.h"
#include "esp_rom_gpio.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "sdmmc_cmd.h"
#include "soc/spi_periph.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "leaf_logfmt.h"
#include "leaf_poll.h"
#include "leaf_units.h"

namespace leaf_log {

static const char *const TAG = "log";
static const char *const MOUNT = "/sd";
static const char *const DIR_ = "/sd/LEAF";
static const gpio_num_t PIN_SD_CS = GPIO_NUM_4, PIN_MISO_DC = GPIO_NUM_35;
static const uint32_t SEG_MAX = 1024 * 1024;       // file size
static const uint32_t SEG_GAP_MS = 10000;          // no frames for this long ends the file
static const uint64_t MIN_FREE = 64ull << 20;      // stop writing new files below this much free space

// ---------------------------------------------------------------- shown on the screen / status page
static volatile bool card_present = false, card_full = false, card_error = false;
static volatile uint32_t card_mb = 0, card_free_mb = 0;
static volatile uint32_t pending_files = 0;        // closed files on the card, not uploaded yet
static volatile uint64_t pending_bytes = 0;
static volatile uint32_t cur_seq = 0, cur_bytes = 0;  // file being written (0 = none)
static volatile uint32_t up_seq = 0, up_size = 0, up_sent = 0;  // upload in progress (0 = none)
static volatile uint32_t up_files = 0, up_fail = 0;  // this power-on
static volatile uint64_t up_bytes = 0;
static volatile uint32_t up_last_ms = 0, up_kbps = 0;
static volatile uint32_t can_frames = 0, can_last_ms = 0, can_lost = 0, ring_lost = 0;
static volatile bool can_ok = false;
static volatile bool wifi_up = false;              // set by the main loop
static volatile bool card_hold = false;            // the film is playing: the card waits (data stays in the buffer)
static volatile uint32_t card_hold_ms = 0;         // since when; never longer than 12 s
static char last_error[64] = "";

// ---------------------------------------------------------------- card lock (also taken by the screen)
static SemaphoreHandle_t lock_ = nullptr;
static void sd_take_() {
  xSemaphoreTake(lock_, portMAX_DELAY);
  gpio_set_direction(PIN_MISO_DC, GPIO_MODE_INPUT);
}
static void sd_give_() {
  gpio_set_direction(PIN_MISO_DC, GPIO_MODE_OUTPUT);
  xSemaphoreGive(lock_);
}
// for the screen: true = drawing allowed now, then call screen_done()
static bool screen_try() { return lock_ == nullptr || xSemaphoreTake(lock_, 0) == pdTRUE; }
static void screen_done() { if (lock_ != nullptr) xSemaphoreGive(lock_); }

// ---------------------------------------------------------------- buffer: CAN task -> writer task
static uint8_t *ring_ = nullptr;
static uint32_t ring_size_ = 0;                    // power of two
static volatile uint32_t head_ = 0, tail_ = 0;     // byte counters; only the CAN task moves head_
struct Event { uint32_t off; uint8_t start; };     // file starts (1) / ends (0) at this byte
static QueueHandle_t events_ = nullptr;

static uint32_t ring_free_() { return ring_size_ - (head_ - tail_); }
static void ring_put_(const uint8_t *p, uint32_t n) {
  uint32_t h = head_, o = h & (ring_size_ - 1), first = ring_size_ - o < n ? ring_size_ - o : n;
  memcpy(ring_ + o, p, first);
  if (n > first) memcpy(ring_, p + first, n - first);
  __sync_synchronize();
  head_ = h + n;
}

// ---------------------------------------------------------------- main loop -> CAN task
struct Frame { uint32_t ms; uint32_t id; uint8_t dlc; uint8_t data[8]; };
static QueueHandle_t frames_q_ = nullptr;          // copies for leaf_can / leaf_carlog (may drop; the log doesn't)
static portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
static leaf_logfmt::Gps gps_box_;
static volatile bool gps_new_ = false;
static uint32_t clock_unix_ = 0, clock_ms_ = 0;    // under mux_

static void post_gps(const leaf_logfmt::Gps &g) {
  portENTER_CRITICAL(&mux_);
  gps_box_ = g;
  gps_new_ = true;
  portEXIT_CRITICAL(&mux_);
}
// UTC seconds at logger time ms (from GPS, or the internet clock)
static void set_clock(uint32_t unix_s, uint32_t ms) {
  portENTER_CRITICAL(&mux_);
  clock_unix_ = unix_s;
  clock_ms_ = ms;
  portEXIT_CRITICAL(&mux_);
}

// ---------------------------------------------------------------- CAN task
static leaf_logfmt::Encoder *enc_ = nullptr;
static bool seg_open_ = false;
static uint32_t seg_bytes_ = 0, seg_clock_ms_ = 0, boot_id_ = 0, last_lost_logged_ = 0;

static void emit_(const uint8_t *p, int n) {
  ring_put_(p, n);
  seg_bytes_ += n;
}

static void seg_end_() {
  if (!seg_open_) return;
  Event e{head_, 0};
  if (xQueueSend(events_, &e, 0) == pdTRUE) seg_open_ = false;  // queue full: the file just carries on
}

static bool seg_start_(uint32_t ms) {
  if (ring_free_() < 256 || uxQueueSpacesAvailable(events_) < 2) return false;
  Event e{head_, 1};
  xQueueSend(events_, &e, 0);
  uint8_t b[64];
  uint32_t cu, cm;
  portENTER_CRITICAL(&mux_);
  cu = clock_unix_; cm = clock_ms_;
  portEXIT_CRITICAL(&mux_);
  uint32_t start_unix = cu ? cu + (int32_t) (ms - cm) / 1000 : 0;
  seg_bytes_ = 0;
  emit_(b, enc_->header(b, esp_random(), ms, start_unix, boot_id_));
  int n = enc_->time(b, ms);
  if (cu) n += enc_->clock(b + n, cu, cm);
  n += enc_->lost(b + n, can_lost + ring_lost);
  emit_(b, n);
  seg_clock_ms_ = ms;
  last_lost_logged_ = can_lost + ring_lost;
  seg_open_ = true;
  return true;
}

// GPS / clock / lost-frame records into the open file
static void side_records_(uint32_t ms) {
  uint8_t b[64];
  if (gps_new_) {
    leaf_logfmt::Gps g;
    portENTER_CRITICAL(&mux_);
    g = gps_box_;
    gps_new_ = false;
    portEXIT_CRITICAL(&mux_);
    if (seg_open_ && ring_free_() > 128) {
      int n = enc_->time(b, ms);
      n += enc_->gps(b + n, g);
      emit_(b, n);
    }
  }
  if (!seg_open_ || ring_free_() < 128) return;
  if (ms - seg_clock_ms_ > 60000) {
    seg_clock_ms_ = ms;
    uint32_t cu, cm;
    portENTER_CRITICAL(&mux_);
    cu = clock_unix_; cm = clock_ms_;
    portEXIT_CRITICAL(&mux_);
    if (cu) { int n = enc_->time(b, ms); n += enc_->clock(b + n, cu, cm); emit_(b, n); }
  }
  uint32_t lost = can_lost + ring_lost;
  if (lost != last_lost_logged_) {
    last_lost_logged_ = lost;
    int n = enc_->time(b, ms);
    n += enc_->lost(b + n, lost);
    emit_(b, n);
  }
}

// one frame into the log (received, or sent by the diagnostic poller below)
static void log_frame_(uint32_t ms, uint32_t id, uint8_t dlc, const uint8_t *data) {
  if (seg_open_ && (seg_bytes_ >= SEG_MAX || enc_->table_full())) seg_end_();
  if (!seg_open_) seg_start_(ms);
  if (!seg_open_ || ring_free_() < 64) { ring_lost = ring_lost + 1; return; }
  uint8_t b[32];
  int n = enc_->time(b, ms);
  int k = enc_->frame(b + n, id, dlc, data);
  if (k == 0) {  // table full: this frame opens the next file
    seg_end_();
    if (!seg_open_ && seg_start_(ms)) { n = enc_->time(b, ms); k = enc_->frame(b + n, id, dlc, data); }
    else { n = 0; }
  }
  if (k == 0) ring_lost = ring_lost + 1;
  if (n + k > 0) emit_(b, n + k);
}

// ---------------------------------------------------------------- diagnostic poller
// Asks the car's control units for their data the way LeafSpy, OVMS and garage tools do: read-only
// diagnostic requests on the OBD port's Car-CAN, answers as ISO-TP (single or multi-frame). The gateway
// passes requests to the units on the EV-CAN (battery, VCM, charger, inverter) while the car is on.
// Every request and every answer goes into the drive log as ordinary frames; the site decodes them.
// Units and addresses: data/leaf/ecus.json -> firmware/leaf_units.h (tools/gen_units.py).
// Plan and data cost: docs/reference/leaf-diag-polling.md.
//
// What it sends, and nothing else (checked in send_req_ before anything goes on the bus):
//   21 xx        KWP2000 read data by local identifier (a data group)
//   22 hh ll     UDS read data by identifier
//   1A xx        KWP2000 read ECU identification
//   18 00 FF 00  KWP2000 read fault codes by status     (read only, never cleared)
//   19 02 FF     UDS read fault codes by status mask    (same)
//   30 00 00     ISO-TP flow control (part of reading a long answer)
// Never: session changes (10), security access (27), clearing codes (14), writes (2E, 3B), actuator or
// routine control (2F, 30 as a service, 31), resets (11).
//
// When (leaf_poll.h decides, from the car's own broadcasts): only while the car is on or charging, never with the
// car off or in accessory mode, and not in the first 15 s after power-on.
//   1. probe: 21 01 to every unit; whoever answers at all (even "not supported") is there.
//   2. poll: the fixed list in leaf_poll.h, each at its own rate; fault codes from every unit every 10 minutes.
//      One request at a time, at least 60 ms apart; about 90 a minute while driving.
// Safety: any sign of trouble on the bus (bus off, error counters >= 96, > 20 bus errors in a second
// once requests have started) stops all requests and goes back to listen-only; it tries again after
// 60 s, at most 3 times per power-on. Units marked safety (brakes, airbag, steering, stability) are only
// asked anything while the motor stands still.
static const bool POLL_ENABLED = true;
static const uint32_t DTC_PERIOD_MS = 600000;    // fault codes, per unit

struct Ecu {
  const char *name;
  uint16_t req, rsp;
  bool safety;
  uint8_t state;        // 0 not asked, 1 answers, 2 silent for now (the battery is asked again every minute,
                        // the others every 10 minutes)
  uint8_t probe_tries;
  uint32_t silent_ms;   // when it went silent
  uint8_t consec_to;    // timeouts in a row (an answering unit that stops answering goes back to silent)
  uint8_t dtc;          // fault code service: 0x19, 0x18, 0 = neither works
  uint32_t ok, timeout, neg, needs_session, last_dtc_ms;
  uint8_t dtc_len;
  uint8_t dtc_data[64]; // latest fault code answer (raw)
};
static Ecu ecus_[sizeof(leaf_units::UNITS) / sizeof(leaf_units::UNITS[0])];
static const int N_ECUS = sizeof(ecus_) / sizeof(ecus_[0]);

static leaf_poll::Car car_;              // what the car is doing (CAN task only)
static leaf_poll::Plan plan_;
static uint8_t read_neg_[leaf_poll::N_READS];  // refusals in a row: 3 = not asked again this power-on
static int8_t read_ecu_[leaf_poll::N_READS];   // the unit of each read, index into ecus_
static volatile uint8_t car_mode = leaf_poll::OFF;
static uint32_t mode_on_ms_ = 0;         // when the car went from off to on or charging

static volatile uint32_t lbc_ok = 0, lbc_timeout = 0, lbc_neg = 0, lbc_tx_fail = 0;  // all units together
static volatile bool poll_on = false, poll_stopped = false;
static char poll_why[48] = "";
static uint8_t poll_restarts_ = 0;
static uint32_t poll_restart_at_ = 0;
static bool poll_sent_any_ = false;

// LBC group answers for the status page (group 1..6), and whole-car battery power from group 1
static uint8_t lbc_data_[6][256];
static uint16_t lbc_len_[6];
// kW, + = taken from the battery. Current: bytes 8-11 of the group 1 answer, signed big-endian, 1/1024 A
// (- = discharge); voltage: bytes 20-21, 1/100 V. Checked on this car against motor torque x speed. Bytes 2-5 hold
// another current value that reads 37 % too high: don't use it (docs/reference/address-audit.md).
static volatile float batt_kw = NAN;
static volatile uint32_t batt_ms = 0;
static volatile float batt_v = NAN, soc_pct = NAN, cap_ah = NAN;  // from the same answer as batt_kw
// Heater and air con, each on its own (VCM 22 12 62, x 250 W, and 22 12 61, x 50 W). Published by others, first asked
// in January 2027: not checked on this car yet. Their sum should follow the car's broadcast climate power (0x510).
static volatile float heater_kw = NAN, ac_kw = NAN;
static volatile uint32_t heater_ms = 0, ac_ms = 0;
// lowest of the 96 cells (group 2), its number from 1, and the battery power read just before
static volatile uint16_t cell_min_mv = 0;
static volatile uint8_t cell_min_no = 0;
static volatile float cell_min_kw = NAN;
static volatile uint32_t cell_min_ms = 0;
// is batt_kw current? It comes every second while driving, every 10 s standing still or charging
static bool batt_fresh() {
  return batt_ms != 0 && esphome::millis() - batt_ms < (car_mode == leaf_poll::DRIVING ? 3000u : 25000u);
}

// the request in flight
static int cur_ecu_ = -1;          // -1 = none
static int cur_read_ = -1;         // index into leaf_poll::READS, or -1
static uint8_t cur_svc_ = 0;
static uint16_t cur_ident_ = 0;
static uint8_t cur_kind_ = 0;      // 0 read, 1 probe, 3 fault codes
static uint32_t poll_t_ = 0, poll_next_ms_ = 0;
static uint8_t rx_buf_[512];
static uint16_t rx_len_ = 0, rx_got_ = 0;
static uint8_t rx_sn_ = 0;

static bool send_raw_(uint32_t ms, uint32_t id, const uint8_t *d) {
  twai_message_t m = {};
  m.identifier = id;
  m.data_length_code = 8;
  memcpy(m.data, d, 8);
  if (twai_transmit(&m, 0) != ESP_OK) { lbc_tx_fail = lbc_tx_fail + 1; return false; }
  log_frame_(ms, id, 8, d);
  return true;
}

// a single-frame request; refuses anything that isn't on the read-only list above
static bool send_req_(uint32_t ms, const Ecu &e, const uint8_t *req, uint8_t n) {
  if (n < 2 || n > 7) return false;
  uint8_t s = req[0];
  bool ok = (s == 0x21 && n == 2) || (s == 0x22 && n == 3) || (s == 0x1A && n == 2) ||
            (s == 0x18 && n == 4 && req[1] == 0x00) || (s == 0x19 && n == 3 && req[1] == 0x02);
  if (!ok) return false;
  uint8_t d[8] = {n, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  memcpy(d + 1, req, n);
  if (!send_raw_(ms, e.req, d)) return false;
  poll_sent_any_ = true;
  return true;
}

static const uint16_t GATEWAY_REQ = 0x797;   // VCM
static uint32_t gw_rest_until_ = 0;          // VCM left alone until then (see poll_tick_)

static void poll_done_(bool ok) {
  uint32_t now = esphome::millis();
  if (cur_ecu_ >= 0) {
    Ecu &e = ecus_[cur_ecu_];
    uint16_t n = rx_got_ < rx_len_ ? rx_got_ : rx_len_;
    if (ok) {
      e.ok++;
      e.consec_to = 0;
      lbc_ok = lbc_ok + 1;
      e.state = 1;
      if (cur_read_ >= 0) {
        read_neg_[cur_read_] = 0;
        plan_.answered(cur_read_, now);
      }
      if (cur_kind_ == 3) {
        uint8_t k = n > sizeof(e.dtc_data) ? sizeof(e.dtc_data) : n;
        portENTER_CRITICAL(&mux_);
        memcpy(e.dtc_data, rx_buf_, k);
        e.dtc_len = k;
        portEXIT_CRITICAL(&mux_);
      }
      if (e.req == GATEWAY_REQ && cur_svc_ == 0x22 && (cur_ident_ == 0x1262 || cur_ident_ == 0x1261) && n >= 4 &&
          rx_buf_[0] == 0x62 && rx_buf_[1] == 0x12 && rx_buf_[2] == (cur_ident_ & 0xFF)) {
        int v = n >= 5 ? (rx_buf_[3] << 8) | rx_buf_[4] : rx_buf_[3];
        if (cur_ident_ == 0x1262) { heater_kw = v <= 40 ? v * 0.25f : NAN; heater_ms = now; }   // over 10 kW: not a reading
        else { ac_kw = v <= 200 ? v * 0.05f : NAN; ac_ms = now; }
      }
      if (e.rsp == 0x7BB && cur_svc_ == 0x21 && cur_ident_ >= 1 && cur_ident_ <= 6) {
        uint16_t k = n > 256 ? 256 : n;
        portENTER_CRITICAL(&mux_);
        memcpy(lbc_data_[cur_ident_ - 1], rx_buf_, k);
        lbc_len_[cur_ident_ - 1] = k;
        portEXIT_CRITICAL(&mux_);
        if (cur_ident_ == 1 && n >= 22 && rx_buf_[0] == 0x61 && rx_buf_[1] == 0x01) {
          int32_t amps = (int32_t) (((uint32_t) rx_buf_[8] << 24) | ((uint32_t) rx_buf_[9] << 16) |
                                    ((uint32_t) rx_buf_[10] << 8) | rx_buf_[11]);
          float volts = ((rx_buf_[20] << 8) | rx_buf_[21]) / 100.0f;
          batt_kw = -volts * (amps / 1024.0f) / 1000.0f;
          batt_ms = now;
          batt_v = volts;
          if (n >= 38) {
            soc_pct = ((rx_buf_[31] << 16) | (rx_buf_[32] << 8) | rx_buf_[33]) / 10000.0f;
            cap_ah = ((rx_buf_[35] << 16) | (rx_buf_[36] << 8) | rx_buf_[37]) / 10000.0f;
          }
        }
        if (cur_ident_ == 2 && n >= 194 && rx_buf_[0] == 0x61 && rx_buf_[1] == 0x02) {
          uint16_t lo = 5000;
          uint8_t no = 0;
          for (int c = 0; c < 96; c++) {
            uint16_t mv = (rx_buf_[2 + 2 * c] << 8) | rx_buf_[3 + 2 * c];
            if (mv > 0 && mv < lo) { lo = mv; no = c + 1; }
          }
          if (no) { cell_min_mv = lo; cell_min_no = no; cell_min_kw = batt_kw; cell_min_ms = now; }
        }
      }
    }
  }
  cur_ecu_ = -1;
  cur_read_ = -1;
  poll_next_ms_ = now + 60;  // a short gap between requests
}

static void poll_timeout_() {
  if (cur_ecu_ >= 0) {
    Ecu &e = ecus_[cur_ecu_];
    e.timeout++;
    lbc_timeout = lbc_timeout + 1;
    // rx_len_ > 0: it began to answer, so it is there
    if (cur_kind_ == 1 && rx_len_ == 0 && ++e.probe_tries >= 2) { e.state = 2; e.silent_ms = esphome::millis(); }
    if (e.state == 1 && ++e.consec_to >= 5) { e.state = 2; e.silent_ms = esphome::millis(); e.consec_to = 0; }
  }
  poll_done_(false);
}

// an answer frame from the unit we asked
static void poll_rx_(uint32_t ms, uint32_t id, const uint8_t *d, uint8_t dlc) {
  if (cur_ecu_ < 0 || id != ecus_[cur_ecu_].rsp || dlc < 2) return;
  Ecu &e = ecus_[cur_ecu_];
  uint8_t type = d[0] >> 4;
  if (type == 0) {  // single frame: short answer, or "7F svc code" = refused
    uint8_t n = d[0] & 0x0F;
    if (n >= 3 && d[1] == 0x7F && d[3] == 0x78) { poll_t_ = ms; return; }  // "busy, answer coming"
    if (n >= 3 && d[1] == 0x7F) {
      e.neg++;
      lbc_neg = lbc_neg + 1;
      e.state = 1;   // it's there, it just won't do that
      e.consec_to = 0;
      uint8_t code = d[3];
      bool unsupported = code == 0x11;   // service not supported at all
      if (code == 0x7E || code == 0x7F || code == 0x22 || code == 0x80) e.needs_session++;
      if (cur_kind_ == 3 && (unsupported || code == 0x12)) e.dtc = e.dtc == 0x19 ? 0x18 : 0;  // try the other way
      if (cur_read_ >= 0 && read_neg_[cur_read_] < 255) read_neg_[cur_read_]++;
      poll_done_(false);
      return;
    }
    rx_len_ = n > 7 ? 7 : n;
    memcpy(rx_buf_, d + 1, rx_len_);
    rx_got_ = rx_len_;
    poll_done_(true);
  } else if (type == 1) {  // first frame: ask for the rest (flow control: send all, no delay)
    rx_len_ = ((d[0] & 0x0F) << 8) | d[1];
    if (rx_len_ > sizeof(rx_buf_)) rx_len_ = sizeof(rx_buf_);
    memcpy(rx_buf_, d + 2, 6);
    rx_got_ = 6;
    rx_sn_ = 1;
    poll_t_ = ms;
    e.state = 1;   // it's there, even if the rest gets lost (the selector unit's always does)
    const uint8_t fc[8] = {0x30, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    if (!send_raw_(ms, e.req, fc)) poll_done_(false);
  } else if (type == 2) {  // consecutive frame
    if (rx_len_ == 0) return;
    if ((d[0] & 0x0F) != (rx_sn_ & 0x0F)) {  // a piece is missing: not asked again before its next turn
      e.timeout++;
      lbc_timeout = lbc_timeout + 1;
      poll_done_(false);
      return;
    }
    rx_sn_++;
    for (int i = 1; i < dlc && rx_got_ < rx_len_; i++) rx_buf_[rx_got_++] = d[i];
    poll_t_ = ms;
    if (rx_got_ >= rx_len_) poll_done_(true);
  }
}

static void twai_mode_(bool normal) {
  twai_stop();
  twai_driver_uninstall();
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(GPIO_NUM_2, GPIO_NUM_1, normal ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
  g.rx_queue_len = 1024;
  g.tx_queue_len = normal ? 8 : 0;
  g.alerts_enabled = TWAI_ALERT_NONE;
  twai_timing_config_t t = TWAI_TIMING_CONFIG_500KBITS();
  twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&g, &t, &f) != ESP_OK || twai_start() != ESP_OK) {
    snprintf(last_error, sizeof(last_error), "CAN driver failed after mode change");
    can_ok = false;
  }
}

static void poll_stop_(const char *why) {
  poll_on = false;
  cur_ecu_ = -1;
  snprintf(poll_why, sizeof(poll_why), "%s", why);
  ESP_LOGW(TAG, "diagnostic requests stopped: %s; back to listen-only", why);
  twai_mode_(false);
  if (poll_restarts_ < 3) poll_restart_at_ = esphome::millis() + 60000;
  else poll_stopped = true;
}

static void poll_restart_check_(uint32_t ms) {
  if (poll_on || poll_stopped || poll_restart_at_ == 0 || (int32_t) (ms - poll_restart_at_) < 0) return;
  poll_restart_at_ = 0;
  poll_restarts_++;
  ESP_LOGI(TAG, "diagnostic requests: trying again (%u of 3)", poll_restarts_);
  twai_mode_(true);
  poll_sent_any_ = false;
  poll_on = true;
}

static void start_req_(uint32_t ms, int ecu, int read, uint8_t kind, uint8_t svc, uint16_t ident) {
  Ecu &e = ecus_[ecu];
  uint8_t r[4];
  uint8_t n;
  if (svc == 0x22) { r[0] = 0x22; r[1] = ident >> 8; r[2] = ident & 0xFF; n = 3; }
  else if (svc == 0x18) { r[0] = 0x18; r[1] = 0x00; r[2] = 0xFF; r[3] = 0x00; n = 4; }  // all codes, any status
  else if (svc == 0x19) { r[0] = 0x19; r[1] = 0x02; r[2] = 0xFF; n = 3; }
  else { r[0] = svc; r[1] = ident & 0xFF; n = 2; }
  if (send_req_(ms, e, r, n)) {
    cur_ecu_ = ecu; cur_read_ = read; cur_kind_ = kind; cur_svc_ = svc; cur_ident_ = ident;
    poll_t_ = ms;
    rx_len_ = rx_got_ = 0;
  } else {
    poll_next_ms_ = ms + 1000;
  }
}

static bool silent_due_(const Ecu &e, uint32_t ms) {
  return e.state == 2 && ms - e.silent_ms > (e.rsp == 0x7BB ? 60000u : 600000u);
}

static void poll_tick_(uint32_t ms) {
  leaf_poll::Mode mode = car_.mode(ms);
  if (mode != leaf_poll::OFF && car_mode == leaf_poll::OFF) {
    mode_on_ms_ = ms;
    for (Ecu &e : ecus_) if (e.state == 2) { e.state = 0; e.probe_tries = 0; }  // just switched on: ask again
  }
  car_mode = mode;
  poll_restart_check_(ms);
  if (!poll_on) return;
  if (cur_ecu_ >= 0) {
    if (ms - poll_t_ > 500) poll_timeout_();
    return;
  }
  // only while the car is on or charging, and not in the first 15 s after power-on
  if (mode == leaf_poll::OFF || ms < 15000 || ms - mode_on_ms_ < 5000) return;
  if ((int32_t) (ms - poll_next_ms_) < 0) return;
  bool standing = car_.still();

  // 1. probe units not asked yet, the VCM last. The VCM is also the gateway to the EV-CAN (battery,
  //    inverter, charger): on 18 Dec 2026 the battery stopped answering right after the VCM had been asked.
  //    So the battery etc. are asked first, and a silent unit is asked again (one try) after the VCM has
  //    been left alone for 6 s: the battery every minute, the others every 10 minutes.
  bool reprobe = false;
  for (int i = 0; i < N_ECUS; i++) {
    Ecu &e = ecus_[i];
    if (silent_due_(e, ms)) reprobe = true;
  }
  if (reprobe && gw_rest_until_ == 0) gw_rest_until_ = ms + 6000;
  bool gw_resting = gw_rest_until_ != 0 && (int32_t) (ms - gw_rest_until_) < 0;
  if (gw_rest_until_ != 0 && !gw_resting) {
    for (int i = 0; i < N_ECUS; i++) {
      Ecu &e = ecus_[i];
      if (silent_due_(e, ms)) { e.state = 0; e.probe_tries = 1; }
    }
    gw_rest_until_ = 0;
  }
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < N_ECUS; i++) {
      Ecu &e = ecus_[i];
      if ((e.req == GATEWAY_REQ) != (pass == 1)) continue;
      if (e.state == 0 && (standing || !e.safety)) { start_req_(ms, i, -1, 1, 0x21, 0x01); return; }
    }
  }
  // 2. the fixed list
  int r = plan_.next(ms, mode, [&](int i) {
    const Ecu &e = ecus_[read_ecu_[i]];
    return e.state == 1 && read_neg_[i] < 3 && !(e.safety && !standing) && !(gw_resting && e.req == GATEWAY_REQ);
  });
  if (r >= 0) {
    plan_.sent(r, ms, mode);
    start_req_(ms, read_ecu_[r], r, 0, leaf_poll::READS[r].svc, leaf_poll::READS[r].ident);
    return;
  }
  // 3. fault codes, every 10 minutes per unit
  if (!plan_.slow_ok(ms)) return;
  for (int i = 0; i < N_ECUS; i++) {
    Ecu &e = ecus_[i];
    if (e.state != 1 || e.dtc == 0 || (e.safety && !standing)) continue;
    if (gw_resting && e.req == GATEWAY_REQ) continue;
    if (e.last_dtc_ms != 0 && ms - e.last_dtc_ms < DTC_PERIOD_MS) continue;
    e.last_dtc_ms = ms;
    plan_.slow_sent(ms);
    start_req_(ms, i, -1, 3, e.dtc, 0);
    return;
  }
}

// before the CAN task starts
static void diag_init_() {
  for (int i = 0; i < N_ECUS; i++) {
    const leaf_units::Unit &u = leaf_units::UNITS[i];
    ecus_[i] = Ecu{};
    ecus_[i].name = u.name; ecus_[i].req = u.req; ecus_[i].rsp = u.rsp; ecus_[i].safety = u.safety;
    ecus_[i].dtc = 0x19;
  }
  for (int r = 0; r < leaf_poll::N_READS; r++)
    for (int i = 0; i < N_ECUS; i++)
      if (ecus_[i].req == leaf_poll::READS[r].req) read_ecu_[r] = i;
}

static void can_task_(void *) {
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(
      GPIO_NUM_2, GPIO_NUM_1, POLL_ENABLED ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
  g.rx_queue_len = 1024;
  g.tx_queue_len = POLL_ENABLED ? 8 : 0;
  g.alerts_enabled = TWAI_ALERT_NONE;
  twai_timing_config_t t = TWAI_TIMING_CONFIG_500KBITS();
  twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&g, &t, &f) != ESP_OK || twai_start() != ESP_OK) {
    ESP_LOGE(TAG, "CAN driver failed to start");
    snprintf(last_error, sizeof(last_error), "CAN driver failed");
    vTaskDelete(nullptr);
    return;
  }
  can_ok = true;
  poll_on = POLL_ENABLED;
  uint32_t last_status = 0, last_err_check = 0, last_bus_errors = 0;
  for (;;) {
    twai_message_t m;
    bool got = twai_receive(&m, pdMS_TO_TICKS(20)) == ESP_OK;
    uint32_t ms = esphome::millis();
    if (got && !m.rtr) {
      can_frames = can_frames + 1;
      can_last_ms = ms;
      Frame fr{ms, m.identifier | (m.extd ? 0x80000000u : 0), (uint8_t) (m.data_length_code > 8 ? 8 : m.data_length_code), {}};
      memcpy(fr.data, m.data, fr.dlc);
      xQueueSend(frames_q_, &fr, 0);
      log_frame_(ms, fr.id, fr.dlc, fr.data);
      car_.frame(ms, fr.id, fr.data, fr.dlc);
      if (fr.id >= 0x700 && fr.id <= 0x7FF && cur_ecu_ >= 0) poll_rx_(ms, fr.id, fr.data, fr.dlc);
    }
    poll_tick_(ms);
    side_records_(ms);
    if (seg_open_ && ms - can_last_ms > SEG_GAP_MS) seg_end_();
    if (ms - last_status > 200) {
      last_status = ms;
      twai_status_info_t s;
      if (twai_get_status_info(&s) == ESP_OK) {
        can_lost = s.rx_missed_count + s.rx_overrun_count;
        if (poll_on) {
          if (s.state == TWAI_STATE_BUS_OFF) poll_stop_("bus off");
          else if (s.tx_error_counter >= 96 || s.rx_error_counter >= 96) poll_stop_("CAN error counters high");
          else if (ms - last_err_check >= 1000) {  // more than 20 bus errors in a second
            // counted only once requests have started: errors while the car wakes up aren't ours
            if (last_err_check != 0 && poll_sent_any_ && s.bus_error_count - last_bus_errors > 20)
              poll_stop_("CAN bus errors");
            last_err_check = ms;
            last_bus_errors = s.bus_error_count;
          }
        }
      }
    }
  }
}

// ---------------------------------------------------------------- card
static sdmmc_card_t *card_ = nullptr;
static FILE *file_ = nullptr;
static uint32_t next_seq_ = 1, oldest_seq_ = 0;   // oldest_seq_: lowest file number that may exist
static nvs_handle_t nvs_ = 0;

// pending_files / pending_bytes change in two tasks
static void pending_add_(int files, int64_t bytes) {
  portENTER_CRITICAL(&mux_);
  int64_t f = (int64_t) pending_files + files, b = (int64_t) pending_bytes + bytes;
  pending_files = f > 0 ? f : 0;
  pending_bytes = b > 0 ? b : 0;
  portEXIT_CRITICAL(&mux_);
}

static void name_(char *b, size_t n, uint32_t seq) { snprintf(b, n, "%s/L%07u.BIN", DIR_, (unsigned) seq); }

static void update_free_() {
  uint64_t total_b = 0, free_b = 0;
  if (esp_vfs_fat_info(MOUNT, &total_b, &free_b) == ESP_OK) {
    card_free_mb = free_b >> 20;
    card_full = free_b < MIN_FREE;
  }
}

// under the lock
static bool mount_() {
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI2_HOST;
  host.max_freq_khz = 20000;
  sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
  dev.host_id = SPI2_HOST;
  dev.gpio_cs = PIN_SD_CS;
  esp_vfs_fat_sdmmc_mount_config_t mc = {};
  mc.format_if_mount_failed = true;
  mc.max_files = 3;
  mc.allocation_unit_size = 32 * 1024;
  // MISO: the card's data comes in on G35 (also the screen's D/C; an input only while locked)
  esp_rom_gpio_connect_in_signal(PIN_MISO_DC, spi_periph_signal[SPI2_HOST].spiq_in, false);
  esp_err_t err = esp_vfs_fat_sdspi_mount(MOUNT, &host, &dev, &mc, &card_);
  if (err != ESP_OK) {
    card_ = nullptr;
    // keep the card deselected while the screen talks on the bus
    gpio_set_direction(PIN_SD_CS, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_SD_CS, 1);
    if (err != ESP_ERR_TIMEOUT && err != ESP_ERR_INVALID_RESPONSE && err != ESP_ERR_NOT_FOUND)
      snprintf(last_error, sizeof(last_error), "card mount failed: %s", esp_err_to_name(err));
    return false;
  }
  card_mb = (uint32_t) (((uint64_t) card_->csd.capacity * card_->csd.sector_size) >> 20);
  mkdir(DIR_, 0775);
  // existing files: count, size, lowest and highest number
  uint32_t lo = 0, hi = 0, n = 0;
  uint64_t bytes = 0;
  DIR *d = opendir(DIR_);
  if (d != nullptr) {
    struct dirent *e;
    while ((e = readdir(d)) != nullptr) {
      unsigned s;
      if (sscanf(e->d_name, "L%7u.BIN", &s) != 1 || s == 0) continue;
      char p[40];
      name_(p, sizeof(p), s);
      struct stat st;
      if (stat(p, &st) != 0) continue;
      n++;
      bytes += st.st_size;
      if (lo == 0 || s < lo) lo = s;
      if (s > hi) hi = s;
    }
    closedir(d);
  }
  portENTER_CRITICAL(&mux_);
  pending_files = n;
  pending_bytes = bytes;
  portEXIT_CRITICAL(&mux_);
  oldest_seq_ = lo ? lo : hi + 1;
  uint32_t stored = 0;
  if (nvs_ != 0) nvs_get_u32(nvs_, "next", &stored);
  next_seq_ = stored > hi + 1 ? stored : hi + 1;
  if (oldest_seq_ == 0) oldest_seq_ = next_seq_;
  update_free_();
  card_present = true;
  card_error = false;
  ESP_LOGI(TAG, "card %u MB, %u MB free, %u files waiting (%u..%u)", (unsigned) card_mb, (unsigned) card_free_mb,
           (unsigned) n, (unsigned) lo, (unsigned) hi);
  return true;
}

static void unmount_() {  // under the lock
  if (file_ != nullptr) { fclose(file_); file_ = nullptr; }
  if (card_ != nullptr) esp_vfs_fat_sdcard_unmount(MOUNT, card_);
  card_ = nullptr;
  card_present = false;
  cur_seq = 0;
  gpio_set_direction(PIN_SD_CS, GPIO_MODE_OUTPUT);
  gpio_set_level(PIN_SD_CS, 1);
}

static void file_open_() {  // under the lock
  if (card_ == nullptr) return;
  update_free_();
  if (card_full) return;
  uint32_t seq = next_seq_++;
  if (nvs_ != 0) { nvs_set_u32(nvs_, "next", next_seq_); nvs_commit(nvs_); }
  char p[40];
  name_(p, sizeof(p), seq);
  file_ = fopen(p, "wb");
  if (file_ == nullptr) {
    snprintf(last_error, sizeof(last_error), "can't create %s", p + 4);
    card_error = true;
    return;
  }
  cur_seq = seq;
  cur_bytes = 0;
}

static void file_close_() {  // under the lock
  if (file_ == nullptr) return;
  fclose(file_);
  file_ = nullptr;
  pending_add_(1, cur_bytes);
  cur_seq = 0;
  cur_bytes = 0;
}

static void writer_task_(void *) {
  static uint8_t buf[16384];  // internal RAM: the card's DMA reads from it directly
  uint32_t last_try = 0, last_sync = 0;
  bool dirty = false;
  bool tried = false;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(100));
    uint32_t now = esphome::millis();
    if (card_hold && now - card_hold_ms < 12000 && ring_free_() > ring_size_ / 2) continue;
    if (card_ == nullptr && (!tried || now - last_try > 30000)) {
      tried = true;
      last_try = now;
      sd_take_();
      mount_();
      sd_give_();
    }
    for (int rounds = 0; rounds < 8; rounds++) {
      Event ev;
      bool have = xQueuePeek(events_, &ev, 0) == pdTRUE;
      uint32_t t = tail_, h = head_;
      uint32_t limit = have && (ev.off - t) <= (h - t) ? ev.off : h;
      if (t == limit) {
        if (!have || ev.off != t) break;
        xQueueReceive(events_, &ev, 0);
        sd_take_();
        file_close_();
        if (ev.start) file_open_();
        sd_give_();
        dirty = false;
        continue;
      }
      uint32_t n = limit - t, o = t & (ring_size_ - 1);
      if (n > ring_size_ - o) n = ring_size_ - o;
      if (n > sizeof(buf)) n = sizeof(buf);
      if (file_ != nullptr) {
        memcpy(buf, ring_ + o, n);
        sd_take_();
        size_t w = fwrite(buf, 1, n, file_);
        if (w != n) {
          snprintf(last_error, sizeof(last_error), "card write failed");
          card_error = true;
          fclose(file_);
          file_ = nullptr;
          unmount_();
        }
        sd_give_();
        cur_bytes = cur_bytes + n;
        dirty = true;
      }
      __sync_synchronize();
      tail_ = t + n;  // no card or no file: the data is dropped
    }
    if (dirty && now - last_sync > 2000) {
      last_sync = now;
      dirty = false;
      sd_take_();
      if (file_ != nullptr) { fflush(file_); fsync(fileno(file_)); }
      sd_give_();
    }
  }
}

// ---------------------------------------------------------------- upload
static const char *upload_url_ = "";
static const char *device_ = "leaf-logger";

// next closed file: its number and size, 0 = none
static uint32_t next_file_(uint32_t *size) {
  uint32_t found = 0;
  sd_take_();
  if (card_ != nullptr) {
    uint32_t limit = cur_seq ? cur_seq : next_seq_;
    while (oldest_seq_ < limit) {
      char p[40];
      name_(p, sizeof(p), oldest_seq_);
      struct stat st;
      if (stat(p, &st) == 0) { found = oldest_seq_; *size = st.st_size; break; }
      oldest_seq_++;
    }
  }
  sd_give_();
  return found;
}

static bool upload_(uint32_t seq, uint32_t size) {
  static uint8_t buf[8192];
  char url[200];
  snprintf(url, sizeof(url), "%s?device=%s&seq=%u&size=%u", upload_url_, device_, (unsigned) seq, (unsigned) size);
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.method = HTTP_METHOD_POST;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = 30000;
  cfg.buffer_size = 1024;
  cfg.buffer_size_tx = 1024;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (c == nullptr) return false;
  esp_http_client_set_header(c, "Content-Type", "application/octet-stream");
  bool ok = false;
  up_seq = seq; up_size = size; up_sent = 0;
  uint32_t t0 = esphome::millis();
  if (esp_http_client_open(c, size) == ESP_OK) {
    char p[40];
    name_(p, sizeof(p), seq);
    uint32_t off = 0;
    bool failed = false;
    while (off < size && !failed) {
      uint32_t n = size - off < sizeof(buf) ? size - off : sizeof(buf);
      sd_take_();
      FILE *f = card_ != nullptr ? fopen(p, "rb") : nullptr;
      size_t r = 0;
      if (f != nullptr) {
        if (fseek(f, off, SEEK_SET) == 0) r = fread(buf, 1, n, f);
        fclose(f);
      }
      sd_give_();
      if (r != n) { failed = true; break; }
      for (uint32_t w = 0; w < n;) {
        int k = esp_http_client_write(c, (const char *) buf + w, n - w);
        if (k <= 0) { failed = true; break; }
        w += k;
      }
      off += n;
      up_sent = off;
    }
    if (!failed && esp_http_client_fetch_headers(c) >= 0) {
      int status = esp_http_client_get_status_code(c);
      char body[256];
      int len = esp_http_client_read_response(c, body, sizeof(body) - 1);
      body[len > 0 ? len : 0] = '\0';
      char want[48];
      snprintf(want, sizeof(want), "\"size\":%u", (unsigned) size);
      ok = status == 200 && strstr(body, "\"ok\":true") != nullptr && strstr(body, want) != nullptr;
      if (!ok) snprintf(last_error, sizeof(last_error), "upload: HTTP %d %.40s", status, body);
    } else if (failed) {
      snprintf(last_error, sizeof(last_error), "upload interrupted at %u KB", (unsigned) (off >> 10));
    }
  } else {
    snprintf(last_error, sizeof(last_error), "upload: no connection");
  }
  esp_http_client_cleanup(c);
  uint32_t dt = esphome::millis() - t0;
  if (ok && dt > 0) up_kbps = (uint32_t) ((uint64_t) size * 8 / dt);
  up_seq = 0; up_size = 0; up_sent = 0;
  return ok;
}

static void upload_task_(void *) {
  uint32_t backoff = 5000;
  vTaskDelay(pdMS_TO_TICKS(20000));  // let Wi-Fi and the first status report settle after boot
  for (;;) {
    if (!wifi_up || card_ == nullptr) { vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
    uint32_t size = 0, seq = next_file_(&size);
    if (seq == 0) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
    if (size == 0) {  // empty file (power cut right after it was created)
      char p[40];
      name_(p, sizeof(p), seq);
      sd_take_(); unlink(p); sd_give_();
      pending_add_(-1, 0);
      continue;
    }
    if (upload_(seq, size)) {
      char p[40];
      name_(p, sizeof(p), seq);
      sd_take_();
      unlink(p);
      sd_give_();
      pending_add_(-1, -(int64_t) size);
      up_files = up_files + 1;
      up_bytes = up_bytes + size;
      up_last_ms = esphome::millis();
      backoff = 5000;
      last_error[0] = '\0';
    } else {
      up_fail = up_fail + 1;
      ESP_LOGW(TAG, "upload of file %u failed: %s", (unsigned) seq, last_error);
      vTaskDelay(pdMS_TO_TICKS(backoff));
      if (backoff < 120000) backoff *= 2;
    }
  }
}

// ---------------------------------------------------------------- start, from on_boot
static void setup(const char *upload_url, const char *device) {
  upload_url_ = upload_url;
  device_ = device;
  lock_ = xSemaphoreCreateMutex();
  events_ = xQueueCreate(32, sizeof(Event));
  frames_q_ = xQueueCreate(512, sizeof(Frame));
  boot_id_ = esp_random();
  if (nvs_open("leaflog", NVS_READWRITE, &nvs_) != ESP_OK) nvs_ = 0;
  ring_size_ = 1 << 20;
  ring_ = (uint8_t *) heap_caps_malloc(ring_size_, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (ring_ == nullptr) {  // no PSRAM: a small buffer in internal RAM
    ring_size_ = 32 * 1024;
    ring_ = (uint8_t *) heap_caps_malloc(ring_size_, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
  enc_ = (leaf_logfmt::Encoder *) heap_caps_malloc(sizeof(leaf_logfmt::Encoder), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (enc_ == nullptr) enc_ = (leaf_logfmt::Encoder *) malloc(sizeof(leaf_logfmt::Encoder));
  if (ring_ == nullptr || enc_ == nullptr || lock_ == nullptr || events_ == nullptr || frames_q_ == nullptr) {
    snprintf(last_error, sizeof(last_error), "out of memory");
    return;
  }
  new (enc_) leaf_logfmt::Encoder();
  gpio_set_direction(PIN_SD_CS, GPIO_MODE_OUTPUT);
  gpio_set_level(PIN_SD_CS, 1);
  gpio_set_pull_mode(PIN_MISO_DC, GPIO_PULLUP_ONLY);  // the card's data line idles high
  diag_init_();
  xTaskCreatePinnedToCore(can_task_, "can", 6144, nullptr, 12, nullptr, 1);
  xTaskCreatePinnedToCore(writer_task_, "sdwrite", 6144, nullptr, 4, nullptr, 0);
  xTaskCreatePinnedToCore(upload_task_, "upload", 10240, nullptr, 2, nullptr, 0);
}

// main loop: hands the received frames to fn(id, data, len, ms); returns how many
template<typename F> static int drain(F fn) {
  if (frames_q_ == nullptr) return 0;
  Frame fr;
  int n = 0;
  while (n < 400 && xQueueReceive(frames_q_, &fr, 0) == pdTRUE) {
    fn(fr.id, fr.data, fr.dlc, fr.ms);
    n++;
  }
  return n;
}

static bool ram_is_psram() { return ring_size_ >= (1u << 20); }

// one line for the screen, and its colour: 0 grey, 1 green, 2 amber, 3 red
static int screen_line(char *b, size_t n) {
  double mb = pending_bytes / 1048576.0;
  if (!card_present) {
    snprintf(b, n, card_error ? "SD: card error, retrying" : "SD: no card");
    return 3;
  }
  if (card_full) { snprintf(b, n, "SD: FULL, %u files to upload", (unsigned) pending_files); return 3; }
  if (up_seq != 0 && up_size > 0) {
    snprintf(b, n, "SD: syncing %u files %.1f MB  %u%%", (unsigned) pending_files, mb,
             (unsigned) ((uint64_t) up_sent * 100 / up_size));
    return 2;
  }
  if (pending_files == 0) {
    if (cur_seq) snprintf(b, n, "SD: synced, logging %.1f MB", cur_bytes / 1048576.0);
    else snprintf(b, n, "SD: synced, %u MB free", (unsigned) card_free_mb);
    return 1;
  }
  snprintf(b, n, "SD: %u files %.1f MB to sync%s", (unsigned) pending_files, mb, wifi_up ? "" : " (no Wi-Fi)");
  return 2;
}

// "sd":{...}, with the trailing comma the status JSON builder expects
static void json(std::string &s) {
  char err[sizeof(last_error)];
  for (size_t i = 0; i < sizeof(err); i++) {
    char c = last_error[i];
    err[i] = c == '"' || c == '\\' || (c != 0 && (unsigned char) c < 0x20) ? '\'' : c;
    if (c == 0) break;
  }
  err[sizeof(err) - 1] = 0;
  char b[480];
  snprintf(b, sizeof(b),
           "\"sd\":{\"card\":%s,\"card_mb\":%u,\"free_mb\":%u,\"full\":%s,\"pending_files\":%u,\"pending_mb\":%.2f,"
           "\"writing\":%u,\"writing_kb\":%u,\"uploading\":%u,\"upload_pct\":%u,\"uploaded_files\":%u,"
           "\"uploaded_mb\":%.2f,\"upload_fail\":%u,\"upload_kbps\":%u,\"can_lost\":%u,\"buf_lost\":%u,"
           "\"buf_kb\":%u,\"psram\":%s,\"error\":\"%s\"},",
           card_present ? "true" : "false", (unsigned) card_mb, (unsigned) card_free_mb, card_full ? "true" : "false",
           (unsigned) pending_files, pending_bytes / 1048576.0, (unsigned) cur_seq, (unsigned) (cur_bytes >> 10),
           (unsigned) up_seq, up_size ? (unsigned) ((uint64_t) up_sent * 100 / up_size) : 0, (unsigned) up_files,
           up_bytes / 1048576.0, (unsigned) up_fail, (unsigned) up_kbps, (unsigned) can_lost, (unsigned) ring_lost,
           (unsigned) ((head_ - tail_) >> 10), ram_is_psram() ? "true" : "false", err);
  s += b;
  // battery controller answers (raw, decoded later), plus poller counters (all units together)
  snprintf(b, sizeof(b), "\"lbc\":{\"on\":%s,\"stopped\":%s,\"why\":\"%s\",\"ok\":%u,\"timeout\":%u,\"neg\":%u,\"tx_fail\":%u,\"groups\":{",
           poll_on ? "true" : "false", poll_stopped ? "true" : "false", poll_why, (unsigned) lbc_ok, (unsigned) lbc_timeout,
           (unsigned) lbc_neg, (unsigned) lbc_tx_fail);
  s += b;
  static const char hx[] = "0123456789ABCDEF";
  for (int i = 0; i < 6; i++) {
    uint8_t d[256];
    uint16_t n;
    portENTER_CRITICAL(&mux_);
    n = lbc_len_[i];
    memcpy(d, lbc_data_[i], n);
    portEXIT_CRITICAL(&mux_);
    snprintf(b, sizeof(b), "%s\"%d\":\"", i ? "," : "", i + 1);
    s += b;
    for (int k = 0; k < n; k++) { s += hx[d[k] >> 4]; s += hx[d[k] & 15]; }
    s += '"';
  }
  s += "}},";
  // mode: what the car is doing, which sets the rates. Every unit: st 1 answers / 2 silent / 0 not asked;
  // dtc = latest fault code answer, raw (59 02 .. UDS, 58 .. KWP)
  snprintf(b, sizeof(b), "\"diag\":{\"mode\":\"%s\",\"restarts\":%u,\"rpm\":%u,\"units\":{",
           leaf_poll::MODE_NAMES[car_mode], (unsigned) poll_restarts_, (unsigned) car_.rpm());
  s += b;
  for (int i = 0; i < N_ECUS; i++) {
    const Ecu &e = ecus_[i];
    snprintf(b, sizeof(b), "%s\"%s\":{\"st\":%u,\"ok\":%u,\"to\":%u,\"neg\":%u,\"ses\":%u,\"dtc_svc\":%u,\"dtc\":\"",
             i ? "," : "", e.name, e.state, (unsigned) e.ok, (unsigned) e.timeout, (unsigned) e.neg, (unsigned) e.needs_session,
             e.dtc);
    s += b;
    uint8_t d[64];
    uint8_t n;
    portENTER_CRITICAL(&mux_);
    n = e.dtc_len;
    memcpy(d, e.dtc_data, n);
    portEXIT_CRITICAL(&mux_);
    for (int k = 0; k < n; k++) { s += hx[d[k] >> 4]; s += hx[d[k] & 15]; }
    s += "\"}";
  }
  s += "}},";
}

}  // namespace leaf_log
