// The logger's screens, in the style of the Serendipity box: near-black glass, chrome script, blue light.
// Plain C++: draws a Model into leaf_gfx::px. leaf_screen.h fills the Model from the car and handles touch;
// tools/render_screens.sh draws the same screens on a PC.
//
// Read while driving: one big figure per screen, few words, nothing smaller than 17 px.
#pragma once
#include <cstdio>
#include "leaf_gfx.h"
#include "leaf_range.h"

namespace leaf_ui {
using namespace leaf_gfx;
namespace art = leaf_art;

static const Rgb WHITE = {244, 247, 250}, GREY = {150, 163, 175}, DIM = {44, 56, 68}, BLUE = {42, 168, 255},
                 ICE = {155, 216, 255}, GREEN = {74, 222, 128}, WARM = {255, 176, 102}, FIRE = {255, 120, 84},
                 AMBER = {251, 191, 36}, RED = {248, 113, 113}, CARD = {12, 19, 27}, EDGE = {30, 47, 63};

enum Page : uint8_t { POWER, RANGE, PACE, TRIP, BATTERY, LOGGER, N_PAGES };   // after LOGGER comes the film
static const char *const TITLES[] = {"Power", "Range", "Pace", "Trip", "Battery", "Logger"};

struct Line { char text[40]; uint8_t state; };   // 0 grey, 1 good, 2 warning, 3 bad

struct Model {
  bool car_on = false, charging = false, cycle = false;
  const leaf_range::Est *est = nullptr;
  const leaf_range::Trip *trip = nullptr;
  leaf_range::Advice advice;
  float v_kmh = NAN, slope = NAN;
  float heater_kw = NAN, ac_kw = NAN;            // separate figures, if the car gives them
  float soc = NAN, gids = NAN, cap_ah = NAN, batt_v = NAN, cell_mv = NAN;
  int cell_no = 0;
  Line lines[6] = {};
  char version[24] = "", hint[48] = "";          // hint: a short message over the bottom of the screen
};

// numbers glide to their new value instead of jumping
struct Glide { float drive = 0, heat = 0, avg = 0; bool set = false; };
static Glide glide;

static uint16_t *back = nullptr;                 // the empty background, drawn once
static const float GX = 104, GY = 134, GR = 92, GW = 11;   // gauge

static void init() {   // px and back must point at memory
  uint16_t *keep = px;
  px = back;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      float dx = (x - 160) / 210.0f, dy = (y - 262) / 120.0f, g = 1 - sqrtf(dx * dx + dy * dy);
      float k = g > 0 ? g * g * 34 : 0, top = x + y * .55f < 190 ? 5.5f : 0;   // blue light from below, a glass reflection above
      static const float BAYER[4] = {.1f, .6f, .85f, .35f};
      float d = BAYER[(x & 1) | (y & 1) << 1] * 7;
      px[y * W + x] = to565({(uint8_t) (4 + k * .18f + top + d * .6f), (uint8_t) (7 + k * .62f + top + d * .4f), (uint8_t) (11 + k + top * 1.2f + d * .6f)});
    }
  px = keep;
  ring_init(GX, GY, GR, GW);
}

// ---------------------------------------------------------------- pieces
static const char *num(char *b, size_t n, float v, int dec) {   // "–" when unknown
  if (std::isnan(v)) snprintf(b, n, "-");
  else { if (fabsf(v) < (dec ? .05f : .5f)) v = 0; snprintf(b, n, "%.*f", dec, v); }
  return b;
}
static const char *kw(char *b, size_t n, float v) { return num(b, n, v, std::isnan(v) || fabsf(v) >= 9.95f ? 0 : 1); }

static void card(int x, int y, int w, int h) { panel(x, y, w, h, 12, CARD, 215); outline(x, y, w, h, 12, EDGE); }

static void frame(const Model &m, Page p) {
  memcpy(px, back, W * H * 2);
  image(art::MINI, 2, -1, .8f, BLUE, [](int, int) { return 1.0f; }, [](int, int) { return 0.0f; });
  text(art::SCRIPT, 36, 27, TITLES[p], WHITE, LEFT, true);
  int x = 312;
  if (m.cycle) {   // the screens change by themselves
    triangle(x - 9, 9, x, 15, x - 9, 21, BLUE); triangle(x - 18, 9, x - 9, 15, x - 18, 21, BLUE);
    x -= 26;
  }
  const char *s = m.charging ? "charging" : !m.car_on ? "car off" : "";
  text(art::TXT, x, 22, s, m.charging ? GREEN : GREY, RIGHT);
  for (int i = 0; i < N_PAGES; i++) {
    float cx = 160 + (i - (N_PAGES - 1) / 2.0f) * 15;
    if (i == p) { glow(cx, 233, 9, BLUE, 120); disc(cx, 233, 3.2f, ICE); }
    else disc(cx, 233, 2.3f, {62, 78, 94});
  }
}

static void banner(const char *s, Rgb c) {   // over the page dots
  int w = width(art::TXT, s) + 30;
  panel(160 - w / 2, 216, w, 24, 12, c);
  text(art::TXT, 160, 234, s, {10, 14, 18}, CENTER);
}

// ---------------------------------------------------------------- 1: power now and average, and the distance left
static float ring_at(float kw) {             // 0 kW a quarter of the way round; root scale, so town driving fills it too
  float f = sqrtf(fminf(fabsf(kw), 80) / 80);
  return kw >= 0 ? 250 + 750 * f : 250 - 250 * fminf(1, f * 1.35f);
}
static void page_power(const Model &m) {
  const leaf_range::Est &e = *m.est;
  char b[32], s[48];
  float now = m.charging ? -e.batt_kw : e.drive_kw, avg = m.trip->avg_drive_kw();
  bool known = !std::isnan(now);
  float shown = known ? glide.drive : 0;
  bool regen = shown < 0 || m.charging;
  Rgb hi = regen ? GREEN : shown > 30 ? FIRE : ICE, lo = regen ? Rgb{20, 120, 80} : Rgb{20, 92, 190};
  ring(250, ring_at(m.charging ? -shown : shown), lo, hi, {19, 31, 43});
  ring_mark(GX, GY, GR, GW, 250, GREY);
  if (!std::isnan(avg) && !m.charging) ring_mark(GX, GY, GR, GW, ring_at(avg), WHITE);
  text(art::HUGE, (int) GX, (int) GY + 24, kw(b, sizeof(b), known ? shown : NAN), WHITE, CENTER);
  text(art::MID, (int) GX, (int) GY + 53, m.charging ? "kW in" : regen && known ? "kW back" : "kW drive", regen && known ? GREEN : ICE, CENTER);
  if (!m.charging) {
    snprintf(s, sizeof(s), "avg %s", kw(b, sizeof(b), avg));
    text(art::MID, (int) GX, (int) GY + 80, s, GREY, CENTER);
  }

  // heater and air con
  card(208, 36, 106, 88);
  float heat = std::isnan(e.climate_kw) ? NAN : glide.heat;
  bool ac = !std::isnan(m.ac_kw) && !std::isnan(m.heater_kw) && m.ac_kw > .1f && m.ac_kw > m.heater_kw;
  Rgb hc = std::isnan(heat) || heat < .1f ? GREY : ac ? ICE : heat > 2.5f ? FIRE : WARM;
  text(art::TXT, 218, 56, ac ? "Air con" : "Heater", hc);
  text(art::TXT, 304, 56, "kW", GREY, RIGHT);
  text(art::BIG, 218, 96, kw(b, sizeof(b), heat), WHITE);
  snprintf(s, sizeof(s), "avg %s", kw(b, sizeof(b), m.trip->avg_heat_kw()));
  text(art::TXT, 218, 117, s, GREY);

  // distance left
  card(208, 130, 106, 78);
  text(art::TXT, 218, 150, "Range", BLUE);
  text(art::TXT, 304, 150, "km", GREY, RIGHT);
  text(art::BIG, 218, 189, num(b, sizeof(b), e.safe_km(), 0), e.weak ? AMBER : WHITE);
  if (!std::isnan(e.km)) bar(218, 196, 86, 5, e.safe_km() / 80, {20, 92, 190}, ICE, {25, 38, 50});
}

// ---------------------------------------------------------------- 2: distance left, and what would change it
static void page_range(const Model &m) {
  const leaf_range::Est &e = *m.est;
  char b[32], s[64];
  bool ok = !std::isnan(e.km);
  int x = text(art::HUGE, 12, 102, num(b, sizeof(b), e.safe_km(), 0), e.weak ? AMBER : WHITE);
  text(art::MID, x + 6, 102, "km", ICE);
  if (!ok) { text(art::MID, 16, 150, "Drive a little and it appears", GREY); return; }
  snprintf(s, sizeof(s), "At %.0f km/h", roundf(e.speed));
  text(art::MID, 308, 60, s, WHITE, RIGHT);
  snprintf(s, sizeof(s), "heater %s kW", num(b, sizeof(b), e.climate_kw, 1));
  text(art::TXT, 308, 82, s, GREY, RIGHT);
  snprintf(s, sizeof(s), "likely %.0f km", e.km);
  text(art::TXT, 308, 103, s, GREEN, RIGHT);

  card(8, 114, 304, 104);
  float slow = fmaxf(40, roundf((e.speed - 20) / 10) * 10), fast = fminf(120, roundf((e.speed + 20) / 10) * 10);
  struct { char name[24]; float km; Rgb c; } row[3];
  snprintf(row[0].name, 24, "At %.0f", slow); row[0].km = leaf_range::km_at(e, slow, true); row[0].c = GREEN;
  snprintf(row[1].name, 24, "At %.0f", fast); row[1].km = leaf_range::km_at(e, fast, true); row[1].c = FIRE;
  snprintf(row[2].name, 24, "No heat"); row[2].km = leaf_range::km_at(e, e.speed, false); row[2].c = WARM;
  const float now = e.safe_km();
  float most = now;
  for (auto &r : row) r.km *= leaf_range::LOW_SIDE;   // cautious, like the big figure
  for (auto &r : row) most = fmaxf(most, r.km);
  for (int i = 0; i < 3; i++) {
    int y = 142 + i * 31;
    text(art::MID, 20, y, row[i].name, WHITE);
    bar(124, y - 13, 126, 10, row[i].km / most, mix(row[i].c, {0, 0, 0}, .55f), row[i].c, {25, 38, 50});
    int t = 124 + (int) (126 * now / most);
    panel(t - 1, y - 17, 2, 18, 1, WHITE, 200);     // where "now" is
    text(art::MID, 302, y, num(b, sizeof(b), row[i].km, 0), WHITE, RIGHT);
  }
}

// ---------------------------------------------------------------- 3: speed advice for this slope
static void page_pace(const Model &m) {
  const leaf_range::Advice &a = m.advice;
  char b[32], s[64];
  bool ok = m.car_on && !std::isnan(a.best);
  float best = roundf(a.best / 5) * 5;
  text(art::TXT, 16, 50, a.saving ? "To get further, km/h" : "Best speed, km/h", GREY);
  text(art::HUGE, 12, 118, num(b, sizeof(b), ok ? best : NAN, 0), a.held || a.saving ? AMBER : WHITE);

  // the slope, drawn
  card(218, 38, 94, 84);
  float g = std::isnan(m.slope) ? 0 : m.slope, k = fminf(1, fmaxf(-1, g / 8)) * 24;
  Rgb sc = g > 1.5f ? WARM : g < -1.5f ? GREEN : BLUE;
  triangle(230, 82, 300, 82, k >= 0 ? 300 : 230, 82 - fabsf(k), sc, 110);
  for (float t = 0; t <= 1; t += .008f) disc(230 + 70 * t, 82 - (k >= 0 ? k * t : -k * (1 - t)), 1.6f, sc);
  if (std::isnan(m.slope)) snprintf(s, sizeof(s), "slope -");
  else snprintf(s, sizeof(s), fabsf(g) < 1 ? "flat" : "%+.0f %%", g);
  text(art::MID, 265, 112, s, WHITE, CENTER);

  // 30 to 120 km/h
  auto at = [](float v) { return 20 + 280 * fminf(1, fmaxf(0, (v - 30) / 90)); };
  const int y = 152;
  panel(20, y - 5, 280, 10, 5, {25, 38, 50});
  if (ok) {
    float lim = fminf(120, std::isnan(a.cap) ? 120 : a.cap);
    for (int i = (int) at(a.far); i <= (int) at(a.best); i++)
      for (int j = -5; j < 5; j++) dot(i, y + j, mix(GREEN, BLUE, (i - at(a.far)) / (at(a.best) - at(a.far) + 1)), 230);
    if (lim < 119) panel((int) at(lim), y - 5, 300 - (int) at(lim), 10, 5, {120, 44, 40});
    disc(at(a.best), y, 8, a.held ? AMBER : ICE);
  }
  if (!std::isnan(m.v_kmh) && m.car_on) {            // you are here
    float c = at(m.v_kmh);
    triangle(c - 8, y - 20, c + 8, y - 20, c, y - 8, WHITE);
  }
  if (ok) {
    snprintf(s, sizeof(s), "furthest %.0f", roundf(a.far / 5) * 5);
    text(art::TXT, 20, y + 27, s, GREEN);
    snprintf(s, sizeof(s), "quickest %.0f", roundf(a.quick / 5) * 5);
    text(art::TXT, 300, y + 27, s, ICE, RIGHT);
    if (a.held) snprintf(s, sizeof(s), "Ease off: weak cell, keep under %.0f kW", a.cap_kw);
    else if (a.saving) snprintf(s, sizeof(s), "Only %.0f km left: slower goes further", m.est->safe_km());
    else snprintf(s, sizeof(s), "Quickest trip with %.0f kW charging", leaf_range::CHARGE_KW);
    text(art::TXT, 160, y + 52, s, a.held || a.saving ? AMBER : GREY, CENTER);
  }
}

// ---------------------------------------------------------------- 4: this trip
static void page_trip(const Model &m) {
  const leaf_range::Trip &t = *m.trip;
  char b[32], s[64];
  card(8, 36, 148, 66); card(164, 36, 148, 66);
  int x = text(art::BIG, 18, 78, num(b, sizeof(b), t.km, t.km < 99.95f ? 1 : 0), WHITE);
  text(art::TXT, x + 4, 78, "km", GREY);
  snprintf(s, sizeof(s), "avg %s km/h", num(b, sizeof(b), t.avg_speed(), 0));
  text(art::TXT, 18, 96, s, GREY);
  float w = t.avg_wh_km();
  text(art::BIG, 174, 78, num(b, sizeof(b), w, 0), std::isnan(w) ? WHITE : w < 150 ? GREEN : w < 190 ? WHITE : WARM);
  text(art::TXT, 174, 96, "Wh per km", GREY);

  // where the energy went
  float total = fmaxf(.001f, fmaxf(0, t.drive_kwh) + t.heat_kwh + t.other_kwh);
  const struct { const char *n; float v; Rgb c; } part[3] = {{"Drive", fmaxf(0, t.drive_kwh), BLUE}, {"Heat", t.heat_kwh, WARM}, {"Other", t.other_kwh, {126, 142, 158}}};
  panel(8, 110, 304, 12, 6, {25, 38, 50});
  float at = 8;
  if (t.any()) for (auto &p : part) {
    float len = 304 * p.v / total;
    for (int i = (int) at; i < (int) (at + len); i++)
      for (int j = 0; j < 12; j++) {
        float d = box_dist(i + .5f - 160, j + .5f - 6, 304, 12, 6);
        if (d < .5f) dot(i, 110 + j, p.c, (int) (255 * (d < -.5f ? 1 : .5f - d)));
      }
    at += len;
  }
  for (int i = 0; i < 3; i++) {
    int cx = 10 + i * 103;
    disc(cx + 4, 137, 4, part[i].c);
    snprintf(s, sizeof(s), "%s %.1f", part[i].n, part[i].v);
    text(art::TXT, cx + 13, 143, s, WHITE);
  }

  // each kilometre
  snprintf(s, sizeof(s), "each km  ·  %.1f kWh won back", t.regen_kwh);
  text(art::TXT, 12, 166, s, GREY);
  for (int i = 0; i < t.n_bars; i++) {
    float v = fminf(1, fmaxf(.04f, t.bars[t.n_bars - 1 - i] / 320));
    int h = (int) (46 * v), bx = 304 - i * 7.5f;
    if (bx < 8) break;
    for (int j = 0; j < h; j++) for (int k = 0; k < 5; k++) dot(bx + k, 218 - j, mix({20, 92, 190}, v > .62f ? FIRE : ICE, (float) j / 40), 255);
  }
}

// ---------------------------------------------------------------- 5: the battery and its weakest cell
static void page_battery(const Model &m) {
  char b[32], s[64];
  float v = m.cell_mv / 1000;
  Rgb c = std::isnan(v) ? GREY : v < 3.0f ? RED : v < 3.3f ? AMBER : GREEN;
  if (m.cell_no) snprintf(s, sizeof(s), "Weakest cell (%d), volts", m.cell_no); else snprintf(s, sizeof(s), "Weakest cell, volts");
  text(art::TXT, 16, 50, s, GREY);
  text(art::HUGE, 12, 118, num(b, sizeof(b), v, 2), c);
  card(214, 38, 98, 84);
  text(art::TXT, 263, 58, "Stay under", GREY, CENTER);
  text(art::BIG, 263, 97, num(b, sizeof(b), m.advice.cap_kw, 0), WHITE, CENTER);
  text(art::TXT, 263, 115, "kW", GREY, CENTER);
  bar(16, 130, 288, 10, std::isnan(v) ? 0 : (v - 2.5f) / 1.65f, {150, 50, 40}, c, {25, 38, 50});

  const leaf_range::Est &e = *m.est;
  const float left = std::isnan(m.gids) ? NAN : fmaxf(0, m.gids - leaf_range::RESERVE_GIDS) * e.wh_gid / 1000;
  const struct { const char *n; float v; int d; const char *u; } q[3] = {
      {"kWh left", left, 1, ""}, {"Charge", m.soc, 0, " %"}, {"Size", m.cap_ah, 0, " Ah"}};
  for (int i = 0; i < 3; i++) {
    int cx = 8 + i * 103;
    card(cx, 150, 98, 66);
    text(art::TXT, cx + 49, 170, q[i].n, GREY, CENTER);
    snprintf(s, sizeof(s), "%s%s", num(b, sizeof(b), q[i].v, q[i].d), q[i].u);
    text(art::MID, cx + 49, 201, s, WHITE, CENTER);
  }
}

// ---------------------------------------------------------------- 6: the logger itself
static void page_logger(const Model &m) {
  static const Rgb C[4] = {GREY, GREEN, AMBER, RED};
  for (int i = 0; i < 6; i++) {
    int y = 56 + i * 27;
    const Line &l = m.lines[i];
    if (!l.text[0]) continue;
    glow(18, y - 6, 11, C[l.state & 3], 90); disc(18, y - 6, 4, C[l.state & 3]);
    text(art::TXT, 34, y, l.text, WHITE);
  }
  text(art::TXT, 160, 213, m.version, GREY, CENTER);
}

static void draw(const Model &m, Page p) {
  // dt is about 0.1 s: most of the way to the new value in half a second
  const leaf_range::Est &e = *m.est;
  float d = m.charging ? -e.batt_kw : e.drive_kw;
  auto ease = [](float &a, float to) { if (!std::isnan(to)) a += glide.set ? (to - a) * .35f : to - a; };
  ease(glide.drive, d); ease(glide.heat, e.climate_kw);
  glide.set = true;
  frame(m, p);
  switch (p) {
    case POWER: page_power(m); break;
    case RANGE: page_range(m); break;
    case PACE: page_pace(m); break;
    case TRIP: page_trip(m); break;
    case BATTERY: page_battery(m); break;
    default: page_logger(m); break;
  }
  if (m.hint[0]) banner(m.hint, ICE);
  else if (e.weak && m.car_on) banner("Weak cell is low: ease off", AMBER);
}

}  // namespace leaf_ui
