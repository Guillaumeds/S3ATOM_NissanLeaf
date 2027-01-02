// The logger's screens, in the style of the Serendipity box: near-black glass, chrome script, blue light.
// Plain C++: draws a Model into leaf_gfx::px. leaf_screen.h fills the Model from the car and handles touch;
// tools/render_screens.sh draws the same screens on a PC.
//
// Every speed on the screens is the one the dashboard would show (Model::dash); the sums use the real speed.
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

enum Page : uint8_t { RANGE, SPEED, POWER, HEAT, PACE, TRIP, BATTERY, LOGGER, N_PAGES };   // after LOGGER comes the film
static const char *const TITLES[] = {"Range", "Speed", "Power", "Heat", "Pace", "Trip", "Battery", "Logger"};

struct Line { char text[40]; uint8_t state; };   // 0 grey, 1 good, 2 warning, 3 bad

struct Model {
  bool car_on = false, charging = false, cycle = false;
  const leaf_range::Est *est = nullptr;
  const leaf_range::Trip *trip = nullptr;
  leaf_range::Advice advice;
  float v_kmh = NAN, slope = NAN;
  float v_dash = NAN, dash_x = 1.12f;            // speed on the dashboard, and how much higher that is than the real one
  float dash(float v) const { return v * dash_x; }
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

// ---------------------------------------------------------------- 3: power now and average, and the distance left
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

  // all heating together, or the air con
  card(208, 36, 106, 88);
  float heat = std::isnan(e.climate_kw) ? NAN : glide.heat;
  bool ac = !std::isnan(m.ac_kw) && !std::isnan(m.heater_kw) && m.ac_kw > .1f && m.ac_kw > m.heater_kw;
  Rgb hc = std::isnan(heat) || heat < .1f ? GREY : ac ? ICE : heat > 2.5f ? FIRE : WARM;
  text(art::TXT, 218, 56, ac ? "Air con" : "Heat", hc);
  text(art::TXT, 304, 56, "kW", GREY, RIGHT);
  text(art::BIG, 218, 96, kw(b, sizeof(b), heat), WHITE);
  snprintf(s, sizeof(s), "avg %s", kw(b, sizeof(b), m.trip->avg_heat_kw()));
  text(art::TXT, 218, 117, s, GREY);

  // distance left
  card(208, 130, 106, 78);
  text(art::TXT, 218, 150, "Left", BLUE);
  text(art::TXT, 304, 150, "km", GREY, RIGHT);
  text(art::BIG, 218, 189, num(b, sizeof(b), e.km, 0), e.weak ? AMBER : WHITE);
  if (!std::isnan(e.km)) bar(218, 196, 86, 5, e.km / 120, {20, 92, 190}, ICE, {25, 38, 50});
}

// gently: 60 on the dash, or less when already slower
static int gentle(const Model &m) {
  const float at = m.dash(m.est->pace);
  int v = 60;
  while (v > 40 && at > 20 && v >= at) v -= 10;
  return v;
}

// ---------------------------------------------------------------- 1: how far, carrying on like this or gently, and the kWh
static void page_range(const Model &m) {
  const leaf_range::Est &e = *m.est;
  char b[32], s[64];
  const bool ok = m.car_on && !std::isnan(e.km);
  auto big = [&](int x0, float km, Rgb c) {
    const int x = text(km >= 99.5f ? art::BIG : art::HUGE, x0, 104, num(b, sizeof(b), km, 0), c);
    text(art::MID, x + 5, 104, "km", ICE);
  };
  const int easy = gentle(m);
  big(12, ok ? e.km : NAN, e.weak ? AMBER : WHITE);
  big(168, ok ? e.km_at(easy / m.dash_x, false) : NAN, GREEN);
  text(art::MID, 14, 131, "like this", WHITE);
  text(art::MID, 170, 131, "gently", GREEN);
  snprintf(s, sizeof(s), "%s kWh/100 km", num(b, sizeof(b), ok ? e.left.wh_km_this_way() / 10 : NAN, 1));
  text(art::TXT, 14, 151, s, GREY);
  snprintf(s, sizeof(s), "at %d, no heat", easy);
  text(art::TXT, 170, 151, s, GREY);

  auto box = [&](int x0, const char *what, float kwh) {
    card(x0, 161, 148, 58);
    const int x = text(art::BIG, x0 + 12, 203, num(b, sizeof(b), kwh, 1), WHITE);
    text(art::TXT, x + 8, 186, "kWh", GREY);
    text(art::TXT, x + 8, 204, what, GREY);
  };
  box(8, "used", m.trip->kwh());
  box(164, "left", ok ? e.left.wh_left() / 1000 : NAN);
}

// ---------------------------------------------------------------- 2: km left against speed (on the dash), present charge and heating
static void page_speed(const Model &m) {
  const leaf_range::Est &e = *m.est;
  char b[32], s[64];
  const bool ok = m.car_on && !std::isnan(e.km);
  const float at = ok && !std::isnan(e.pace) ? m.dash(e.pace) : NAN;
  const float X0 = 44, X1 = 308, Y0 = 196, Y1 = 50, V0 = 30, V1 = 130, KNOWN = 100;   // few recordings above KNOWN
  auto reach = [&](float d) { return ok ? e.km_at(d / m.dash_x) : 0; };
  float hi = 0;
  for (float d = V0; d <= V1; d += 5) hi = fmaxf(hi, reach(d));
  const float step = hi > 80 ? 25 : hi > 40 ? 20 : hi > 20 ? 10 : hi > 8 ? 5 : 2;
  hi = fmaxf(step, ceilf(hi / step) * step);
  auto px_ = [&](float d) { return X0 + (X1 - X0) * (d - V0) / (V1 - V0); };
  auto py_ = [&](float km) { return Y0 - (Y0 - Y1) * km / hi; };
  for (float u = 0; u <= hi + .1f; u += step) {
    panel((int) X0, (int) py_(u), (int) (X1 - X0), 1, 0, EDGE);
    snprintf(s, sizeof(s), "%.0f", u);
    text(art::TXT, (int) X0 - 7, (int) py_(u) + 6, s, GREY, RIGHT);
  }
  for (int d = 40; d <= 100; d += 20) {
    snprintf(s, sizeof(s), "%d", d);
    text(art::TXT, (int) px_(d), 216, s, fabsf(at - d) < 10 ? WHITE : GREY, CENTER);
  }
  text(art::TXT, 312, 216, "km/h", GREY, RIGHT);
  auto tint = [](float d) { return mix(BLUE, FIRE, fminf(1, fmaxf(0, (d - 70) / 60))); };
  for (int i = (int) X0; ok && i <= (int) X1; i++) {        // light under the curve
    const float d = V0 + (i - X0) * (V1 - V0) / (X1 - X0), t = py_(reach(d));
    for (int j = (int) t + 1; j < (int) Y0; j++) dot(i, j, tint(d), (int) (80 * (1 - (j - t) / (Y0 - t + 1))));
  }
  for (float d = V0; ok && d <= V1; d += .25f) {
    if (d > KNOWN && ((int) ((d - KNOWN) / 2.5f) & 1)) continue;   // dashed: worked out, not measured
    disc(px_(d), py_(reach(d)), 2.1f, tint(d));
  }
  if (!ok) return;
  const int easy = gentle(m);
  disc(px_(easy), py_(reach(easy)), 5, GREEN);
  if (at >= V0) {                                           // you are here
    const float d = fminf(V1, at), cx = px_(d), cy = py_(reach(d));
    panel((int) cx, (int) cy, 1, (int) (Y0 - cy), 0, WHITE, 150);
    glow(cx, cy, 17, ICE, 150); disc(cx, cy, 6, WHITE);
  }
  // in the corner the curve leaves free: top right
  const bool now = at >= V0;
  snprintf(s, sizeof(s), "%s km at %.0f", num(b, sizeof(b), reach(now ? at : easy), 0), now ? at : (float) easy);
  text(art::MID, (int) X1, 72, s, now ? WHITE : GREEN, RIGHT);
  text(art::TXT, (int) X1, 90, "km left", GREY, RIGHT);
  snprintf(s, sizeof(s), "heat %s kW", num(b, sizeof(b), e.left.heat, 1));
  text(art::TXT, (int) X0 + 8, (int) Y0 - 8, s, GREY);
}

// ---------------------------------------------------------------- 4: the heating going on and off, and the driving
static void page_heat(const Model &m) {
  const leaf_range::Est &e = *m.est;
  const leaf_range::Trip &t = *m.trip;
  char b[32], s[64];
  int x = text(art::HUGE, 12, 98, num(b, sizeof(b), t.avg_heat_kw(), 1), WARM);
  text(art::MID, x + 5, 98, "kW", ICE);
  text(art::TXT, 14, 119, "average this trip", GREY);
  card(190, 36, 122, 88);
  snprintf(s, sizeof(s), "on %.0f %%", t.hours > 0 ? 100 * t.heat_h / t.hours : 0);
  text(art::TXT, 202, 57, s, WHITE);
  snprintf(s, sizeof(s), "%d %s", t.cycles, t.cycles == 1 ? "time" : "times");
  text(art::TXT, 202, 78, s, WHITE);
  const float v = std::isnan(e.pace) ? 50 : fmaxf(30, e.pace), more = e.km_at(v, false) - e.km_at(v);
  snprintf(s, sizeof(s), "no heat: +%s", num(b, sizeof(b), more, 0));
  text(art::TXT, 202, 110, s, GREEN);

  panel(12, 190, 296, 1, 0, EDGE);
  for (int i = 0; i < t.n_heat; i++) {                      // half a minute a bar, the last 45 minutes
    const int h = (int) (56 * fminf(1, t.heat[t.n_heat - 1 - i] / 5)), bx = 306 - i * 3;
    if (bx < 12) break;
    for (int k = 0; k < h; k++) { const Rgb c = mix({150, 84, 40}, FIRE, k / 56.0f); dot(bx, 189 - k, c, 255); dot(bx + 1, 189 - k, c, 255); }
  }
  text(art::TXT, 14, 211, "Driving", BLUE);
  const bool ok = t.any();
  const float pct = (e.style / leaf_range::STYLE_START - 1) * 100;       // against this car's recorded drives
  if (!ok) snprintf(s, sizeof(s), "-");
  else if (fabsf(pct) < 5) snprintf(s, sizeof(s), "as usual, avg %.0f km/h", m.dash(t.avg_speed()));
  else snprintf(s, sizeof(s), "%.0f %% %s, avg %.0f km/h", fabsf(pct), pct > 0 ? "harder" : "gentler", m.dash(t.avg_speed()));
  text(art::TXT, 308, 211, s, !ok || fabsf(pct) < 5 ? WHITE : pct > 0 ? WARM : GREEN, RIGHT);
}

// ---------------------------------------------------------------- 5: speed advice for this slope
static void page_pace(const Model &m) {
  const leaf_range::Advice &a = m.advice;
  char b[32], s[64];
  bool ok = m.car_on && !std::isnan(a.best);
  float best = roundf(m.dash(a.best) / 5) * 5;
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

  // 30 to 130 km/h on the dashboard
  auto at = [&](float v) { return 20 + 280 * fminf(1, fmaxf(0, (m.dash(v) - 30) / 100)); };
  const int y = 152;
  panel(20, y - 5, 280, 10, 5, {25, 38, 50});
  if (ok) {
    float lim = std::isnan(a.cap) ? 120 : a.cap;
    for (int i = (int) at(a.far); i <= (int) at(a.best); i++)
      for (int j = -5; j < 5; j++) dot(i, y + j, mix(GREEN, BLUE, (i - at(a.far)) / (at(a.best) - at(a.far) + 1)), 230);
    if (m.dash(lim) < 129) panel((int) at(lim), y - 5, 300 - (int) at(lim), 10, 5, {120, 44, 40});
    disc(at(a.best), y, 8, a.held ? AMBER : ICE);
  }
  if (!std::isnan(m.v_kmh) && m.car_on) {            // you are here
    float c = at(m.v_kmh);
    triangle(c - 8, y - 20, c + 8, y - 20, c, y - 8, WHITE);
  }
  if (ok) {
    snprintf(s, sizeof(s), "furthest %.0f", roundf(m.dash(a.far) / 5) * 5);
    text(art::TXT, 20, y + 27, s, GREEN);
    snprintf(s, sizeof(s), "quickest %.0f", roundf(m.dash(a.quick) / 5) * 5);
    text(art::TXT, 300, y + 27, s, ICE, RIGHT);
    if (a.held) snprintf(s, sizeof(s), "Ease off: weak cell, keep under %.0f kW", a.cap_kw);
    else if (a.saving) snprintf(s, sizeof(s), "Only %.0f km left: slower goes further", m.est->km);
    else snprintf(s, sizeof(s), "Quickest trip with %.0f kW charging", leaf_range::CHARGE_KW);
    text(art::TXT, 160, y + 52, s, a.held || a.saving ? AMBER : GREY, CENTER);
  }
}

// ---------------------------------------------------------------- 6: this trip
static void page_trip(const Model &m) {
  const leaf_range::Trip &t = *m.trip;
  char b[32], s[64];
  card(8, 36, 148, 66); card(164, 36, 148, 66);
  int x = text(art::BIG, 18, 78, num(b, sizeof(b), t.km, t.km < 99.95f ? 1 : 0), WHITE);
  text(art::TXT, x + 4, 78, "km", GREY);
  snprintf(s, sizeof(s), "avg %s km/h", num(b, sizeof(b), m.dash(t.avg_speed()), 0));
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

// ---------------------------------------------------------------- 7: the battery and its weakest cell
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
  const float left = std::isnan(e.left.soc) ? NAN : e.left.wh_left() / 1000;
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

// ---------------------------------------------------------------- 8: the logger itself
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

// ---------------------------------------------------------------- touch
// Fed with the finger's place every 20 ms or so. A swipe counts as soon as the finger has gone far enough sideways.
struct Gesture {
  enum Act : uint8_t { NONE, TAP, HOLD, LEFT, RIGHT };
  static const int SWIPE_PX = 45, STILL_PX = 20;
  static const uint32_t HOLD_MS = 700;
  bool down = false, used = false, moved = false;
  int x0 = 0, y0 = 0, dx = 0;
  uint32_t since = 0;
  Act step(bool touching, int x, int y, uint32_t now) {
    if (!touching) {
      const bool tap = down && !used;
      down = false;
      return !tap ? NONE : abs(dx) > SWIPE_PX * 2 / 3 ? (dx < 0 ? LEFT : RIGHT) : TAP;   // a short flick counts too
    }
    if (!down) { down = true; used = moved = false; x0 = x; y0 = y; dx = 0; since = now; return NONE; }
    if (used) return NONE;
    const int dy = y - y0;
    dx = abs(x - x0) > abs(dy) ? x - x0 : 0;
    if (abs(x - x0) > STILL_PX || abs(dy) > STILL_PX) moved = true;
    if (abs(dx) >= SWIPE_PX) { used = true; return dx < 0 ? LEFT : RIGHT; }
    if (!moved && now - since > HOLD_MS) { used = true; return HOLD; }
    return NONE;
  }
};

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
    case SPEED: page_speed(m); break;
    case HEAT: page_heat(m); break;
    case PACE: page_pace(m); break;
    case TRIP: page_trip(m); break;
    case BATTERY: page_battery(m); break;
    default: page_logger(m); break;
  }
  if (m.hint[0]) banner(m.hint, ICE);
  else if (e.weak && m.car_on) banner("Weak cell is low: ease off", AMBER);
}

}  // namespace leaf_ui
