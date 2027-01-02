// Distance left, version 1 (2 January 2027). Found from the recorded drives: docs/reference/range-formula.md.
// Fixed constants: they change only after a review of new drives. No safety margin.
//
//   km = (charge % - EMPTY_PCT) x WH_PER_PCT / (Wh per km)
//
//   this way   Wh/km = 0.75 x use over about the last 8 km, everything included
//                    + 0.25 x what the speed of the last 700 m costs, in this drive's style, heating as in the last 10 min
//   steady     Wh/km = 1.11 x flat-road use at that speed + loads / speed
#pragma once
#include <cmath>

namespace range_formula {

static const float EMPTY_PCT = 20;                 // the controller's charge (LBC group 1 / 0x55B) when the car's gids reach 0
static const float WH_PER_PCT = 175;               // energy the battery gave for each 1 %
static const float START_WH_KM = 150, START_DRIVE = 135, START_KM = 3;   // the first kilometres lean on the usual figure
static const float AVG_KM = 8, SPEED_KM = 0.7f, HEAT_S = 600, NOW_SHARE = 0.25f, REAL_ROAD = 1.11f;
static const float HEAT_X = 1.2f, OTHER_KW = 0.35f;

static float road(float v) { return 80.4f + 0.0105f * v * v; }      // Wh/km, flat, real km/h, without loads

struct Range {
  float km_ = 0, all_ = 0, drive_ = 0, model_ = 0;   // the last kilometres, fading: km, Wh in all, Wh driving, Wh by road()
  float d_ = 0, dv_ = 0;                             // the last 700 m: km, km x speed
  float heat = 0, soc = NAN;                         // kW from the battery, averaged over 10 min; charge %
  bool heat_set_ = false;

  // Once a second. Real speed (km/h); battery, climate (0x510 figure) and other loads in kW; charge %. NaN = unknown.
  void step(float v, float batt_kw, float climate_kw, float other_kw, float soc_pct, float dt) {
    if (!std::isnan(soc_pct)) soc = soc_pct;
    const float h = std::isnan(climate_kw) ? 0 : climate_kw * HEAT_X, o = std::isnan(other_kw) ? OTHER_KW : other_kw;
    if (!heat_set_) { heat = h; heat_set_ = true; }
    heat += (h - heat) * fminf(1, dt / HEAT_S);
    if (std::isnan(v)) return;
    const float dx = v * dt / 3600, f = expf(-dx / SPEED_KM), g = expf(-dx / AVG_KM);
    d_ = d_ * f + dx;
    dv_ = dv_ * f + dx * v;
    if (std::isnan(batt_kw)) return;
    km_ = km_ * g + dx;
    all_ = all_ * g + batt_kw * dt / 3.6f;
    drive_ = drive_ * g + (batt_kw - h - o) * dt / 3.6f;
    model_ = model_ * g + road(v) * dx;
  }
  float wh_left() const { return fmaxf(0, soc - EMPTY_PCT) * WH_PER_PCT; }
  float wh_km_this_way() const {
    const float avg = (all_ + START_WH_KM * START_KM) / (km_ + START_KM);
    if (d_ < 0.1f) return avg;
    const float v = dv_ / d_, style = (drive_ + START_DRIVE * START_KM) / (model_ + 119 * START_KM);
    const float now = style * road(v) + (heat + OTHER_KW) * 1000 / fmaxf(15, v);
    return fmaxf(60, (1 - NOW_SHARE) * avg + NOW_SHARE * now);
  }
  float km_this_way() const { return wh_left() / wh_km_this_way(); }
  // v: real km/h (dash / 1.12)
  static float wh_km_steady(float v, float heat_kw) { return REAL_ROAD * road(v) + (heat_kw + OTHER_KW) * 1000 / v; }
  float km_steady(float v, bool with_heat) const { return wh_left() / wh_km_steady(v, with_heat ? heat : 0); }
};

}  // namespace range_formula
