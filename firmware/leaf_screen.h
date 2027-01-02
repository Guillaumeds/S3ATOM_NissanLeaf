// The screen on the logger: plays the Serendipity film at power-on, then the pages of leaf_ui.h.
//
// Touch:  tap   next page, and stay there (after the last page the film plays and it starts again);
//               during the film: skip it; while the pages change by themselves: stop on this one
//         hold  let the pages change by themselves every 5 s (remembered after a restart)
//
// Everything is drawn into memory (PSRAM) and only the 8-row strips that changed go to the screen, because the SD
// card shares its wires. The film (firmware/components/leaf_film) is decoded a few pictures ahead by a task of its
// own on core 0 with the JPEG decoder in the chip's ROM. It keeps to the clock: if decoding or the card is slow,
// pictures are left out and it still ends on time.
#pragma once
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "esp32s3/rom/tjpgd.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "esphome/components/display/display.h"
#include "esphome/components/i2c/i2c_bus.h"
#include "esphome/core/hal.h"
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
static const uint32_t CYCLE_MS = 5000, HOLD_MS = 700, RESET_AFTER_MS = 15 * 60000;

static esphome::display::Display *lcd_ = nullptr;
static esphome::i2c::I2CBus *i2c_ = nullptr;
static uint16_t *canvas_ = nullptr, *shown_ = nullptr;   // being drawn / what the screen shows now
static uint16_t *strip_ = nullptr;                       // internal RAM, for the SPI transfer
static bool ready_ = false, all_ = true;                 // all_: send every strip
static leaf_ui::Model model;
static uint8_t page_ = leaf_ui::POWER;
static uint32_t page_ms_ = 0, draw_ms_ = 0, hint_until_ = 0;
static int slide_ = 0;                                   // steps left of the slide to a new page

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
static void push_slide_(int off) {                       // the new page comes in from the right; off = its left edge
  static uint16_t row[W * STRIP];
  for (int y = 0; y < H; y += STRIP) {
    for (int j = 0; j < STRIP; j++) {
      memcpy(row + j * W, shown_ + (y + j) * W + (W - off), off * 2);
      memcpy(row + j * W + off, canvas_ + (y + j) * W, (W - off) * 2);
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
static uint32_t film_ms_ = 0, film_asked_ = 0;
static int film_frames_ = 0, film_fps_ = 20, film_drawn_ = 0;

struct Feed { const uint8_t *p, *end; uint16_t *out; };
static UINT feed_in_(JDEC *j, BYTE *buf, UINT n) {
  Feed *f = (Feed *) j->device;
  UINT left = f->end - f->p;
  if (n > left) n = left;
  if (buf != nullptr) memcpy(buf, f->p, n);
  f->p += n;
  return n;
}
static UINT feed_out_(JDEC *j, void *bitmap, JRECT *r) {
  Feed *f = (Feed *) j->device;
  const uint8_t *s = (const uint8_t *) bitmap;
  for (int y = r->top; y <= r->bottom; y++)
    for (int x = r->left; x <= r->right; x++, s += 3)
      if (x < W && y < H) f->out[y * W + x] = leaf_gfx::to565({s[0], s[1], s[2]});
  return 1;
}
static uint32_t film_at_(int i) { uint32_t v; memcpy(&v, leaf_film_start + 8 + 4 * i, 4); return v; }

static void film_task_(void *) {
  static uint8_t pool[3600] __attribute__((aligned(4)));
  for (;;) {
    if (!film_start_) { film_idle_ = true; vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    film_idle_ = false;
    int next = 0;
    while (film_start_ && next < film_frames_) {
      if (next <= film_now_) next = film_now_ + 1;       // behind: leave pictures out
      if (next >= film_frames_) break;
      Slot *s = nullptr;
      for (auto &k : slots_) if (!k.full) { s = &k; break; }
      if (s == nullptr) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
      JDEC jd;
      Feed f{leaf_film_start + film_at_(next), leaf_film_start + film_at_(next + 1), s->px};
      if (jd_prepare(&jd, feed_in_, pool, sizeof(pool), &f) == JDR_OK && jd_decomp(&jd, feed_out_, 0) == JDR_OK) {
        s->frame = next;
        __sync_synchronize();
        s->full = true;
      }
      next++;
      vTaskDelay(1);
    }
    while (film_start_) vTaskDelay(pdMS_TO_TICKS(20));   // wait until it has been shown
  }
}

static bool film_play_() {
  if (film_frames_ == 0 || !film_idle_) return false;
  for (auto &k : slots_) k.full = false;
  film_now_ = -1;
  film_ms_ = 0;
  film_drawn_ = 0;
  film_asked_ = esphome::millis();
  film_on_ = film_start_ = true;
  return true;
}
static void go_(uint8_t p, bool slide);
static void film_end_() {
  ESP_LOGI(TAG, "film: %d of %d pictures shown", film_drawn_, film_frames_);
  leaf_status::film_shown = film_drawn_;
  leaf_status::film_total = film_frames_;
  film_on_ = film_start_ = false;
  leaf_log::card_hold = false;
  go_(leaf_ui::POWER, false);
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
  push_(best->px);
  leaf_log::screen_done();
  film_drawn_++;
  int f = best->frame;
  for (auto &k : slots_) if (k.full && k.frame <= f) k.full = false;
}

// ---------------------------------------------------------------- pages and touch
static void hint_(const char *s, uint32_t ms) {
  snprintf(model.hint, sizeof(model.hint), "%s", s);
  hint_until_ = esphome::millis() + ms;
}
static void go_(uint8_t p, bool slide) {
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
static void tap_() {
  leaf_status::taps++;
  if (film_on_) { film_end_(); return; }
  model.hint[0] = 0;
  if (model.cycle) { cycle_(false); hint_("Staying here. Tap: next", 2500); return; }
  if (page_ + 1 < leaf_ui::N_PAGES) go_(page_ + 1, true);
  else if (!film_play_()) go_(leaf_ui::POWER, true);
}
static void held_() {
  if (film_on_) return;
  cycle_(!model.cycle);
  hint_(model.cycle ? "Changing every 5 seconds" : "Staying here. Tap: next", 2500);
}

// FT6336 touch chip, 0x38 on the internal I2C bus: register 2 = number of fingers
static void touch_(uint32_t now) {
  static uint32_t last = 0, since = 0;
  static uint8_t errors = 0;
  static bool down = false, used = false;
  if (now - last < (errors > 20 ? 5000u : 30u)) return;
  last = now;
  uint8_t reg = 0x02, n = 0;
  if (i2c_->write_readv(0x38, &reg, 1, &n, 1) != esphome::i2c::ERROR_OK) {
    if (errors > 20) leaf_status::touch_ok = 0;
    if (errors < 255 && ++errors == 21) ESP_LOGW(TAG, "touch chip not answering");
    return;
  }
  errors = 0;
  leaf_status::touch_ok = 1;
  n &= 0x0F;
  bool t = n == 1 || n == 2;
  if (t && !down) { down = true; used = false; since = now; }
  else if (t && !used && now - since > HOLD_MS) { used = true; held_(); }
  else if (!t && down) { down = false; if (!used) tap_(); }
}

// every 10 ms, from the main loop
static void tick() {
  if (!ready_) return;
  uint32_t now = esphome::millis();
  touch_(now);
  if (film_on_) { film_tick_(now); return; }
  if (hint_until_ != 0 && (int32_t) (now - hint_until_) > 0) { hint_until_ = 0; model.hint[0] = 0; draw_ms_ = 0; }
  if (model.cycle && slide_ == 0 && now - page_ms_ > CYCLE_MS) go_(page_ >= leaf_ui::BATTERY ? leaf_ui::POWER : page_ + 1, true);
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
  if (draw_ms_ != 0 && now - draw_ms_ < (page_ == leaf_ui::POWER ? 125u : 330u)) return;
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
        leaf_can::climate_kw, leaf_can::other_kw, leaf_can::gids, cell_ok ? (float) leaf_log::cell_min_mv : NAN};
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

static uint16_t *pic_() { return (uint16_t *) heap_caps_calloc(W * H, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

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
  hint_("Tap: next page.  Hold: auto", 14000);

  bool film = leaf_film_end - leaf_film_start > 16 && memcmp(leaf_film_start, "FLM1", 4) == 0;
  for (auto &k : slots_) { k.px = film ? pic_() : nullptr; film = film && k.px != nullptr; }
  if (!film) return;
  film_frames_ = leaf_film_start[4] | leaf_film_start[5] << 8;
  film_fps_ = leaf_film_start[6] | leaf_film_start[7] << 8;
  if (xTaskCreatePinnedToCore(film_task_, "film", 5120, nullptr, 3, nullptr, 0) != pdPASS) { film_frames_ = 0; return; }
  leaf_log::card_hold = film_play_();
}

}  // namespace leaf_screen
