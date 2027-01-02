// The screen on the logger: plays the Serendipity film at power-on, then the pages of leaf_ui.h.
//
// Touch:  tap or swipe left   next page, and stay there
//         swipe right         the page before
//         the charge plug lock switch on the dash: auto side = next, lock side = the page before (car on, not charging)
//         hold                let the pages change by themselves every 5 s (remembered after a restart)
// The film sits between the last page and the first, in both directions; a tap or swipe skips it.
//
// Everything is drawn into memory (PSRAM) and only the 8-row strips that changed go to the screen, because the SD
// card shares its wires. The film (firmware/components/leaf_film) is decoded a few pictures ahead by a task of its
// own on core 0 with Espressif's esp_new_jpeg. It keeps to the clock: if decoding or the card is slow,
// pictures are left out and it still ends on time.
#pragma once
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "esp_jpeg_dec.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "esphome/components/display/display.h"
#include "esphome/components/i2c/i2c_bus.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "leaf_can.h"
#include "leaf_gps.h"
#include "leaf_log.h"
#include "leaf_status.h"
#include "leaf_ui.h"

extern "C" const uint8_t leaf_film_start[], leaf_film_end[];

namespace leaf_screen {

static const char *const TAG = "screen";
static const int W = leaf_gfx::W, H = leaf_gfx::H, STRIP = 8;
static const uint32_t CYCLE_MS = 5000, RESET_AFTER_MS = 15 * 60000;

static esphome::display::Display *lcd_ = nullptr;
static esphome::i2c::I2CBus *i2c_ = nullptr;
static uint16_t *canvas_ = nullptr, *shown_ = nullptr;   // being drawn / what the screen shows now
static uint16_t *strip_ = nullptr;                       // internal RAM, for the SPI transfer
static bool ready_ = false, all_ = true;                 // all_: send every strip
static leaf_ui::Model model;
static uint8_t page_ = leaf_ui::RANGE;
static uint32_t page_ms_ = 0, draw_ms_ = 0, hint_until_ = 0;
static int slide_ = 0;                                   // steps left of the slide to a new page
static bool back_ = false;                               // sliding to the page before: it comes in from the left
static uint8_t after_film_ = leaf_ui::RANGE;

static void send_(int y, const uint16_t *src) {          // one strip
  for (int i = 0; i < W * STRIP; i++) strip_[i] = __builtin_bswap16(src[i]);
  lcd_->draw_pixels_at(0, y, W, STRIP, (const uint8_t *) strip_, esphome::display::COLOR_ORDER_RGB,
                       esphome::display::COLOR_BITNESS_565, true, 0, 0, 0);
}
static void push_(const uint16_t *pic) {
  for (int y = 0; y < H; y += STRIP) {
    const uint16_t *s = pic + y * W;
    uint16_t *o = shown_ + y * W;
    if (!all_ && memcmp(s, o, W * STRIP * 2) == 0) continue;
    memcpy(o, s, W * STRIP * 2);
    send_(y, s);
  }
  all_ = false;
}
static void push_film_(const uint16_t *pic) {            // whole picture, already in the screen's byte order: no compare, no copy
  for (int y = 0; y < H; y += STRIP) {
    memcpy(strip_, pic + y * W, W * STRIP * 2);
    lcd_->draw_pixels_at(0, y, W, STRIP, (const uint8_t *) strip_, esphome::display::COLOR_ORDER_RGB,
                         esphome::display::COLOR_BITNESS_565, true, 0, 0, 0);
  }
  all_ = true;                                           // shown_ no longer matches the screen
}
static void push_slide_(int off) {                       // off = how much of the old page still shows
  static uint16_t row[W * STRIP];
  for (int y = 0; y < H; y += STRIP) {
    for (int j = 0; j < STRIP; j++) {
      const uint16_t *was = shown_ + (y + j) * W, *now = canvas_ + (y + j) * W;
      if (back_) {
        memcpy(row + j * W, now + off, (W - off) * 2);
        memcpy(row + j * W + (W - off), was, off * 2);
      } else {
        memcpy(row + j * W, was + (W - off), off * 2);
        memcpy(row + j * W + off, now, (W - off) * 2);
      }
    }
    send_(y, row);
  }
}

// ---------------------------------------------------------------- the film
struct Slot { uint16_t *px; volatile int frame; volatile bool full; };
static const int SLOTS = 6;
static Slot slots_[SLOTS] = {};
static volatile bool film_on_ = false, film_start_ = false, film_idle_ = true;
static volatile int film_now_ = -1;                      // picture the clock is at
static esphome::HighFrequencyLoopRequester film_loop_;
static uint32_t film_ms_ = 0, film_asked_ = 0;
static int film_frames_ = 0, film_fps_ = 20, film_drawn_ = 0;

static uint32_t film_at_(int i) { uint32_t v; memcpy(&v, leaf_film_start + 8 + 4 * i, 4); return v; }

static void film_task_(void *) {
  jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
  cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_BE;
  jpeg_dec_handle_t dec = nullptr;
  for (;;) {
    if (!film_start_) { film_idle_ = true; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    film_idle_ = false;
    if (dec == nullptr && jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) { dec = nullptr; film_start_ = false; continue; }
    int next = 0;
    while (film_start_ && next < film_frames_) {
      if (next <= film_now_) next = film_now_ + 1;       // behind: leave pictures out
      if (next >= film_frames_) break;
      Slot *s = nullptr;
      for (auto &k : slots_) if (!k.full) { s = &k; break; }
      if (s == nullptr) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
      jpeg_dec_io_t io = {};
      jpeg_dec_header_info_t info = {};
      io.inbuf = (uint8_t *) leaf_film_start + film_at_(next);
      io.inbuf_len = film_at_(next + 1) - film_at_(next);
      io.outbuf = (uint8_t *) s->px;
      if (jpeg_dec_parse_header(dec, &io, &info) == JPEG_ERR_OK && info.width == W && info.height == H &&
          jpeg_dec_process(dec, &io) == JPEG_ERR_OK) {
        s->frame = next;
        __sync_synchronize();
        s->full = true;
      }
      next++;
      vTaskDelay(1);
    }
    while (film_start_) vTaskDelay(pdMS_TO_TICKS(20));   // wait until it has been shown
    jpeg_dec_close(dec);                                 // 10 KB
    dec = nullptr;
  }
}

static bool film_play_(uint8_t then) {
  if (film_frames_ == 0 || !film_idle_) return false;
  for (auto &k : slots_) k.full = false;
  film_now_ = -1;
  film_ms_ = 0;
  film_drawn_ = 0;
  film_asked_ = esphome::millis();
  after_film_ = then;
  leaf_log::card_hold_ms = film_asked_;                  // the card shares the screen's wires: let it wait
  leaf_log::card_hold = true;
  film_on_ = film_start_ = true;
  film_loop_.start();                                    // no pauses in the main loop meanwhile
  return true;
}
static void go_(uint8_t p, bool slide, bool back = false);
static void film_end_(int to = -1) {
  ESP_LOGI(TAG, "film: %d of %d pictures shown", film_drawn_, film_frames_);
  leaf_status::film_shown = film_drawn_;
  leaf_status::film_total = film_frames_;
  film_on_ = film_start_ = false;
  film_loop_.stop();
  leaf_log::card_hold = false;
  go_(to < 0 ? after_film_ : to, false);
}
static void film_tick_(uint32_t now) {
  if (film_ms_ == 0) {                                   // start with a few pictures in hand
    int n = 0;
    for (auto &k : slots_) n += k.full;
    if (n >= SLOTS - 1) film_ms_ = now;
    else if (now - film_asked_ > 2000) film_end_();      // decoder isn't working: no film
    return;
  }
  int at = (int) ((now - film_ms_) * film_fps_ / 1000);
  if (at >= film_frames_) { film_end_(); return; }
  film_now_ = at;
  Slot *best = nullptr;
  for (auto &k : slots_) if (k.full && k.frame <= at && (best == nullptr || k.frame > best->frame)) best = &k;
  if (best == nullptr || !leaf_log::screen_try()) return;
  const uint32_t t0 = esphome::millis();
  push_film_(best->px);
  leaf_log::screen_done();
  leaf_status::push_ms = (int) (esphome::millis() - t0);
  film_drawn_++;
  int f = best->frame;
  for (auto &k : slots_) if (k.full && k.frame <= f) k.full = false;
}

// ---------------------------------------------------------------- pages and touch
static void hint_(const char *s, uint32_t ms) {
  snprintf(model.hint, sizeof(model.hint), "%s", s);
  hint_until_ = esphome::millis() + ms;
}
static void go_(uint8_t p, bool slide, bool back) {
  back_ = back;
  page_ = p;
  page_ms_ = esphome::millis();
  draw_ms_ = 0;
  slide_ = slide ? 5 : 0;
}
static void cycle_(bool on) {
  model.cycle = on;
  page_ms_ = esphome::millis();
  draw_ms_ = 0;
  nvs_handle_t h;
  if (nvs_open("screen", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, "cycle", on); nvs_commit(h); nvs_close(h); }
}
static void next_() {
  if (film_on_) film_end_(leaf_ui::RANGE);
  else if (page_ + 1 < leaf_ui::N_PAGES) go_(page_ + 1, true);
  else if (!film_play_(leaf_ui::RANGE)) go_(leaf_ui::RANGE, true);
}
static void before_() {
  if (film_on_) film_end_(leaf_ui::N_PAGES - 1);
  else if (page_ > 0) go_(page_ - 1, true, true);
  else if (!film_play_(leaf_ui::N_PAGES - 1)) go_(leaf_ui::N_PAGES - 1, true, true);
}
static void by_hand_() {                                 // the driver chose a page: stay on it
  hint_until_ = 0;
  model.hint[0] = 0;
  if (model.cycle) cycle_(false);
}
static void held_() {
  if (film_on_) return;
  cycle_(!model.cycle);
  hint_(model.cycle ? "Changing every 5 seconds" : "Staying on this screen", 2500);
}

// FT6336 touch chip, 0x38 on the internal I2C bus: register 2 = number of fingers, 3-6 = x and y (12 bits each)
// of the first, in the picture's own directions (0,0 top left), as in M5Stack's own library
static void touch_(uint32_t now) {
  static uint32_t last = 0;
  static uint8_t errors = 0;
  static leaf_ui::Gesture finger;
  typedef leaf_ui::Gesture G;
  if (now - last < (errors > 20 ? 5000u : 20u)) return;
  last = now;
  uint8_t reg = 0x02, r[5] = {};
  if (i2c_->write_readv(0x38, &reg, 1, r, 5) != esphome::i2c::ERROR_OK) {
    if (errors > 20) leaf_status::touch_ok = 0;
    if (errors < 255 && ++errors == 21) ESP_LOGW(TAG, "touch chip not answering");
    return;
  }
  errors = 0;
  leaf_status::touch_ok = 1;
  const uint8_t n = r[0] & 0x0F;
  const G::Act act = finger.step(n == 1 || n == 2, (r[1] & 0x0F) << 8 | r[2], (r[3] & 0x0F) << 8 | r[4], now);
  if (act == G::TAP) leaf_status::taps++;
  if (act == G::LEFT || act == G::RIGHT) { leaf_status::swipes++; leaf_status::swipe_dx = finger.dx; }
  if (act == G::HOLD) held_();
  else if (act == G::RIGHT) { by_hand_(); before_(); }
  else if (act != G::NONE) { by_hand_(); next_(); }
}

// every 10 ms, from the main loop
static void tick() {
  if (!ready_) return;
  uint32_t now = esphome::millis();
  touch_(now);
  if (leaf_can::flick != 0) {
    const bool on = leaf_can::flick > 0;
    leaf_can::flick = 0;
    leaf_status::flicks++;
    if (leaf_log::car_mode != leaf_poll::CHARGING) {
      by_hand_();
      if (on) next_(); else before_();
    }
  }
  if (film_on_) { film_tick_(now); return; }
  if (hint_until_ != 0 && (int32_t) (now - hint_until_) > 0) { hint_until_ = 0; model.hint[0] = 0; draw_ms_ = 0; }
  if (model.cycle && slide_ == 0 && now - page_ms_ > CYCLE_MS) next_();
  if (slide_ > 0) {
    if (!leaf_log::screen_try()) return;
    if (slide_ == 5) leaf_ui::draw(model, (leaf_ui::Page) page_);
    slide_--;
    static const int OFF[5] = {0, 14, 50, 110, 200};     // slows down as it arrives
    if (slide_ > 0) push_slide_(OFF[slide_]);
    else { all_ = true; push_(canvas_); draw_ms_ = now; }
    leaf_log::screen_done();
    return;
  }
  if (draw_ms_ != 0 && now - draw_ms_ < (page_ == leaf_ui::POWER /* the gauge moves */ ? 125u : 330u)) return;
  if (!leaf_log::screen_try()) return;
  draw_ms_ = now;
  leaf_ui::draw(model, (leaf_ui::Page) page_);
  push_(canvas_);
  leaf_log::screen_done();
  leaf_status::draw_ms = (int) (esphome::millis() - now);
}

static void line(int i, uint8_t state, const char *fmt, ...) {   // a line of the Logger page
  va_list a;
  va_start(a, fmt);
  vsnprintf(model.lines[i].text, sizeof(model.lines[i].text), fmt, a);
  va_end(a);
  model.lines[i].state = state;
}

// once a second: the sums, then the figures for the pages
static void second() {
  using namespace leaf_range;
  static uint32_t last_on = 0;
  const uint32_t now = esphome::millis();
  const bool on = leaf_can::active();
  if (on && last_on != 0 && now - last_on > RESET_AFTER_MS) { est.reset(); trip = Trip(); slope = Slope(); cell_cap = CellCap(); }
  if (on) last_on = now;
  const bool charging = leaf_log::car_mode == leaf_poll::CHARGING;
  const bool cell_ok = leaf_log::cell_min_ms != 0 && now - leaf_log::cell_min_ms < 40000;

  In in{leaf_can::speed_kmh, leaf_log::batt_fresh() ? (float) leaf_log::batt_kw : NAN, leaf_can::motor_kw,
        leaf_can::climate_kw, leaf_can::other_kw, leaf_can::gids, cell_ok ? (float) leaf_log::cell_min_mv : NAN, leaf_log::soc_pct,
        leaf_can::demist};
  if (on) {
    est.step(in, 1);
    if (!charging) trip.step(est, in.v_kmh, 1);
    slope.step(in.v_kmh, leaf_gps::has_fix() ? leaf_gps::alt_m : NAN, 1);
    slope.sensor(in.v_kmh, leaf_can::push_ms2, 1);
    static uint32_t cell_seen = 0;
    if (cell_ok && leaf_log::cell_min_ms != cell_seen) {
      cell_seen = leaf_log::cell_min_ms;
      cell_cap.add(leaf_log::cell_min_mv, leaf_log::cell_min_kw);
    }
  } else {
    est.drive_kw = est.climate_kw = est.batt_kw = NAN;
    est.weak = false;
  }
  leaf_ui::Model &m = model;
  m.est = &est;
  m.trip = &trip;
  m.car_on = on;
  m.charging = charging;
  m.v_kmh = in.v_kmh;
  m.v_dash = leaf_can::dash_kmh;
  if (in.v_kmh > 30 && m.v_dash > 30) m.dash_x += (fminf(1.2f, fmaxf(1.0f, m.v_dash / in.v_kmh)) - m.dash_x) * 0.05f;
  m.slope = slope.percent();
  m.gids = leaf_can::gids;
  auto recent = [&](uint32_t t) { return t != 0 && now - t < 40000; };
  // Separate heater and air con figures: never checked on this car, so only used if they add up to the total
  float hk = leaf_log::heater_kw, ak = leaf_log::ac_kw, total = leaf_can::climate_kw;
  bool split = recent(leaf_log::heater_ms) && recent(leaf_log::ac_ms) && fabsf(hk + ak - total) < 0.3f + 0.3f * total;
  m.heater_kw = split ? hk : NAN;
  m.ac_kw = split ? ak : NAN;
  m.soc = leaf_log::soc_pct;
  m.cap_ah = leaf_log::cap_ah;
  m.batt_v = leaf_log::batt_v;
  m.cell_mv = in.cell_min_mv;
  m.cell_no = cell_ok ? leaf_log::cell_min_no : 0;
  m.advice = advise(est, m.slope, cell_cap.kw());
}

static uint16_t *pic_() {   // on 16 bytes, for the JPEG decoder
  return (uint16_t *) heap_caps_aligned_calloc(16, W * H, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

// before the logging tasks start, so the card waits for the film (at most until it ends)
static void setup(esphome::display::Display *lcd, esphome::i2c::I2CBus *bus, const char *version) {
  lcd_ = lcd;
  i2c_ = bus;
  canvas_ = pic_();
  shown_ = pic_();
  leaf_ui::back = pic_();
  leaf_gfx::ring_px = (leaf_gfx::RingPx *) heap_caps_malloc(sizeof(leaf_gfx::RingPx) * leaf_gfx::RING_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  strip_ = (uint16_t *) heap_caps_malloc(W * STRIP * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  if (!canvas_ || !shown_ || !leaf_ui::back || !leaf_gfx::ring_px || !strip_) { ESP_LOGE(TAG, "no memory for the screen"); return; }
  leaf_gfx::px = canvas_;
  leaf_ui::init();
  snprintf(model.version, sizeof(model.version), "%s", version);
  second();
  nvs_handle_t h;
  uint8_t c = 0;
  if (nvs_open("screen", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cycle", &c); nvs_close(h); }
  model.cycle = c != 0;
  ready_ = true;
  hint_("Tap or swipe.  Hold: auto", 14000);

  bool film = leaf_film_end - leaf_film_start > 16 && memcmp(leaf_film_start, "FLM1", 4) == 0;
  for (auto &k : slots_) { k.px = film ? pic_() : nullptr; film = film && k.px != nullptr; }
  if (!film) return;
  film_frames_ = leaf_film_start[4] | leaf_film_start[5] << 8;
  film_fps_ = leaf_film_start[6] | leaf_film_start[7] << 8;
  if (xTaskCreatePinnedToCore(film_task_, "film", 8192, nullptr, 3, nullptr, 0) != pdPASS) { film_frames_ = 0; return; }
  film_play_(leaf_ui::RANGE);
}

}  // namespace leaf_screen
