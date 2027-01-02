// Power split and distance left, for the screen. Plain C++ (no ESPHome, no requests to the car), so
// tools/test_range.sh can run the same code over recorded drives.
//
// Power, at the battery:
//   heating     = heater + air con + rear window demister (12 V; its share is what the other loads take above their
//                 normal level while it's on, about 0.35 kW). The seat warmers have no known signal yet.
//   auxiliaries = heater + air con (0x510 figure x 1.2, what the battery really supplies) + lights, fans, 12 V etc.
//                 (0x510 energy counter; 0.35 kW if missing)
//   driving     = whole-car battery power - auxiliaries (negative = regenerating)
//
// Distance left = energy left / energy per km, "if you carry on at this speed with this heater":
//   energy per km  road load F + K v^2 + R / v (steady driving on the flat, docs/reference/slope-speed.md) at the speed
//                  of the last kilometre or so, times how this drive has compared with that formula over the last ~8 km (wind, wet, tyres, style), plus auxiliaries / average speed.
//   energy left    the car's gids down to RESERVE_GIDS, times the Wh each gid has really given. Nominally a gid is
//                  80 Wh, but cell 18 sags under load and the car then takes gids away: nonstop drives of 10 km and
//                  more gave 26 to 84 Wh (Dec 2026). It starts at PRIOR_WH and learns during the drive. The state of
//                  charge is not used: it doesn't see the weak cell.
#pragma once
#include <cmath>
#include <cstdint>

namespace leaf_range {

static const float CLIMATE_X = 1.2f, OTHER_KW = 0.35f, DEMIST_KW = 0.35f;
static const float ROAD_F = 80.4f, ROAD_K = 0.0105f, ROAD_R = 150;   // Wh/km; K per (km/h)^2; R in W
static const float PRIOR_WH = 50, PRIOR_GIDS = 15;         // Wh per gid before this drive has shown its own
static const float WH_MIN = 20, WH_MAX = 80;
static const float RESERVE_GIDS = 5;                       // the last few a Leaf can't use; no safety margin in here
static const float STYLE_PRIOR_KM = 2, STYLE_START = 1.1f, STYLE_KM = 8, WH_KM = 15, SPEED_KM = 0.7f;
static const float WEAK_CELL_MV = 3000;                    // a cell under this while driving: warn

struct In {
  float v_kmh, batt_kw, motor_kw, climate_kw, other_kw;    // NaN = unknown (batt_kw: NaN when stale)
  float gids, cell_min_mv;
  bool demist = false;                                     // rear window demister on
};

struct Est {
  // results
  float heat_avg = NAN, other_avg = NAN;     // last 10 minutes or so: the heater switches on and off
  float drive_kw = NAN, climate_kw = NAN /* all heating */, other_kw = NAN, aux_kw = NAN, batt_kw = NAN;
  float speed = NAN, wh_km = NAN, wh_gid = PRIOR_WH, style = STYLE_START, km = NAN;
  float pace = NAN, km_pace = NAN;           // speed of the last few seconds (the last km when standing), km left at it
  bool weak = false;
  // state
  float d_ = 0, dv_ = 0, t_ = 0;             // recent distance (km), distance x speed, hours
  float e_act_ = 0, e_mod_ = 0;              // Wh, driving: real and formula
  float wh_ = 0, dg_ = 0, g_last_ = NAN;     // Wh taken and gids lost in this drive
  float km_slow_ = NAN, pace_ = NAN;
  int weak_s_ = 0;

  void reset() { *this = Est(); }

  static float road(float v) { return ROAD_F + ROAD_K * v * v + ROAD_R / fmaxf(v, 10); }

  // Wh per km at another speed, flat road, with as many stops as over the last km
  float wh_at(float v, bool heater = true) const {
    const float moving = d_ > 0.2f && t_ > 0 && speed > 1 ? fminf(1, d_ / t_ / speed) : 1;
    const float other = std::isnan(other_avg) ? OTHER_KW : other_avg, aux = other + (heater && !std::isnan(heat_avg) ? heat_avg : 0);
    return style * road(v) + aux * 1000 / fmaxf(15.0f, v * moving);
  }
  float km_at(float v, bool heater = true) const { return km * wh_km / wh_at(v, heater); }   // NaN until km is known

  // once a second (dt in seconds)
  void step(const In &in, float dt) {
    if (!(dt > 0) || dt > 5) dt = 1;
    climate_kw = std::isnan(in.climate_kw) ? NAN : in.climate_kw * CLIMATE_X;
    other_kw = std::isnan(in.other_kw) ? OTHER_KW : in.other_kw;
    if (in.demist) {                         // move its share from the other loads to the heating
      const float d = std::isnan(in.other_kw) ? DEMIST_KW : fminf(DEMIST_KW * 1.5f, fmaxf(0, in.other_kw - OTHER_KW));
      if (std::isnan(in.other_kw)) other_kw += d;
      climate_kw = (std::isnan(climate_kw) ? 0 : climate_kw) + d;
      other_kw -= d;
    }
    aux_kw = (std::isnan(climate_kw) ? 0 : climate_kw) + other_kw;
    if (!std::isnan(in.batt_kw)) batt_kw = in.batt_kw;
    else if (!std::isnan(in.motor_kw)) batt_kw = (in.motor_kw >= 0 ? in.motor_kw / 0.9f : in.motor_kw * 0.9f) + aux_kw;
    else batt_kw = NAN;
    bool still = !std::isnan(in.v_kmh) && in.v_kmh < 1 && !(fabsf(in.motor_kw) >= 0.1f);
    if (still && !std::isnan(batt_kw)) {     // standing: everything the battery gives is auxiliaries
      drive_kw = 0;
      aux_kw = batt_kw > 0 ? batt_kw : 0;
      other_kw = aux_kw - (std::isnan(climate_kw) ? 0 : climate_kw);
      if (other_kw < 0) { other_kw = 0; climate_kw = aux_kw; }
    } else {
      drive_kw = batt_kw - aux_kw;
    }

    auto avg = [&](float &a, float x) { if (!std::isnan(x)) a = std::isnan(a) ? x : a + (x - a) * dt / 600; };
    avg(heat_avg, climate_kw); avg(other_avg, other_kw);

    if (in.cell_min_mv > 0 && in.cell_min_mv < WEAK_CELL_MV) weak_s_ = 120;   // keep the warning up for 2 minutes
    else if (weak_s_ > 0) weak_s_--;
    weak = weak_s_ > 0;

    if (std::isnan(in.v_kmh)) return;
    const float h = dt / 3600, dx = in.v_kmh * h;
    auto fade = [&](float km) { return expf(-dx / km); };
    float f = fade(SPEED_KM);
    d_ = d_ * f + dx; dv_ = dv_ * f + dx * in.v_kmh; t_ = t_ * f + h;
    if (!std::isnan(drive_kw) && dx > 0) {
      f = fade(STYLE_KM);
      e_act_ = e_act_ * f + drive_kw * h * 1000;
      e_mod_ = e_mod_ * f + road(in.v_kmh) * dx;
    }
    if (!std::isnan(batt_kw)) {
      f = fade(WH_KM);
      wh_ = wh_ * f + batt_kw * h * 1000;
      dg_ *= f;
    }
    if (!std::isnan(in.gids)) {
      if (!std::isnan(g_last_)) {
        if (fabsf(in.gids - g_last_) < 20) dg_ += g_last_ - in.gids;
        else { wh_ = 0; dg_ = 0; }           // a jump: charged or restarted, not driving
      }
      g_last_ = in.gids;
    }
    style = (e_act_ + STYLE_START * STYLE_PRIOR_KM * road(50)) / (e_mod_ + STYLE_PRIOR_KM * road(50));
    style = fminf(1.8f, fmaxf(0.6f, style));
    float den = PRIOR_GIDS + dg_;
    wh_gid = den < 5 ? WH_MAX : (PRIOR_GIDS * PRIOR_WH + wh_) / den;
    wh_gid = fminf(WH_MAX, fmaxf(WH_MIN, wh_gid));

    pace_ = std::isnan(pace_) ? in.v_kmh : pace_ + (in.v_kmh - pace_) * fminf(1.0f, dt / 4);
    if (d_ < 0.2f || std::isnan(g_last_)) { km = km_pace = NAN; pace = pace_; return; }   // needs a couple of hundred metres
    speed = dv_ / d_;
    wh_km = wh_at(speed);
    float now = fmaxf(0.0f, g_last_ - RESERVE_GIDS) * wh_gid / wh_km;
    km_slow_ = std::isnan(km_slow_) ? now : km_slow_ + (now - km_slow_) * fminf(1.0f, dt / 15);
    km = km_slow_;
    pace = in.v_kmh > 15 && pace_ > 15 ? pace_ : speed;
    km_pace = km_at(pace);
  }
};

// ---------------------------------------------------------------- this trip: totals and averages
struct Trip {
  static const int BARS = 40;
  float km = 0, hours = 0;                                 // hours: since it first moved, stops included
  float drive_kwh = 0, heat_kwh = 0, other_kwh = 0, regen_kwh = 0;   // drive: net of what braking gave back
  float bars[BARS];                                        // Wh/km of each of the last kilometres, newest last
  int n_bars = 0;
  static const int HEATS = 92;
  float heat[HEATS];                                       // heating kW, half a minute each, newest last
  int n_heat = 0, cycles = 0;                              // cycles: times the heating came on
  float heat_h = 0, hs_ = 0, ht_ = 0;                      // hours with it on
  bool heat_on = false;
  float bar_km_ = 0, bar_wh_ = 0;

  void step(const Est &e, float v_kmh, float dt) {
    if (std::isnan(v_kmh) || (hours == 0 && v_kmh < 1)) return;
    const float h = dt / 3600, dx = v_kmh * h;
    hours += h;
    km += dx;
    if (std::isnan(e.batt_kw)) return;
    drive_kwh += e.drive_kw * h;
    if (e.drive_kw < 0) regen_kwh -= e.drive_kw * h;
    if (!std::isnan(e.climate_kw)) {
      heat_kwh += e.climate_kw * h;
      if (!heat_on && e.climate_kw > .4f) { heat_on = true; cycles++; }
      else if (heat_on && e.climate_kw < .15f) heat_on = false;
      if (heat_on) heat_h += h;
      hs_ += e.climate_kw * dt; ht_ += dt;
      if (ht_ >= 30) {
        if (n_heat == HEATS) { for (int i = 1; i < HEATS; i++) heat[i - 1] = heat[i]; n_heat--; }
        heat[n_heat++] = hs_ / ht_;
        hs_ = ht_ = 0;
      }
    }
    other_kwh += e.other_kw * h;
    bar_km_ += dx;
    bar_wh_ += e.batt_kw * h * 1000;
    if (bar_km_ >= 1) {
      if (n_bars == BARS) { for (int i = 1; i < BARS; i++) bars[i - 1] = bars[i]; n_bars--; }
      bars[n_bars++] = bar_wh_ / bar_km_;
      bar_km_ = bar_wh_ = 0;
    }
  }
  bool any() const { return hours > 0.003f; }              // about 10 s of driving
  float kwh() const { return drive_kwh + heat_kwh + other_kwh; }
  float avg_drive_kw() const { return any() ? drive_kwh / hours : NAN; }
  float avg_heat_kw() const { return any() ? heat_kwh / hours : NAN; }
  float avg_wh_km() const { return km > 0.3f ? kwh() * 1000 / km : NAN; }
  float avg_speed() const { return any() ? km / hours : NAN; }
};

// ---------------------------------------------------------------- slope of the road
// The car's own acceleration sensor less the change of speed, over about 5 s: quick, but its zero shifts from drive
// to drive. GPS height (least squares through a point every 50 m over the last 400 m) is slow and wanders by metres,
// but has no such shift, so it corrects the sensor's zero over a few minutes. Either one works alone.
struct Slope {
  static const int N = 9;
  float d[N], a[N];
  int n = 0;
  float dist = 0, next = 0, sum_ = 0;
  int cnt_ = 0;
  float v_last_ = NAN, fast_ = NAN, slow_ = NAN, zero_ = 0;    // sensor: 5 s average, average over the GPS stretch, correction
  int learned_ = 0;

  void sensor(float v_kmh, float push_ms2, float dt) {     // after step(), once a second
    if (std::isnan(v_kmh) || std::isnan(push_ms2)) { v_last_ = v_kmh; fast_ = NAN; return; }
    if (!std::isnan(v_last_)) {
      const float s = (push_ms2 - (v_kmh - v_last_) / 3.6f / dt) / 9.81f * 100;
      fast_ = std::isnan(fast_) ? s : fast_ + (s - fast_) * fminf(1, dt / 5);
      slow_ = std::isnan(slow_) ? s : slow_ + (s - slow_) * fminf(1, v_kmh / 3.6f * dt / 200);
      const float g = gps();
      if (!std::isnan(g) && v_kmh > 20) {
        learned_ += learned_ < 120;
        zero_ += (g - slow_ - zero_) * dt / (learned_ < 120 ? 60 : 180);
      }
    }
    v_last_ = v_kmh;
  }
  float percent() const {
    return std::isnan(fast_) ? gps() : fminf(15.0f, fmaxf(-15.0f, fast_ + zero_));
  }

  void step(float v_kmh, float alt_m, float dt) {
    if (std::isnan(v_kmh) || std::isnan(alt_m)) { if (std::isnan(alt_m)) n = 0; return; }
    dist += v_kmh * dt / 3.6f;
    sum_ += alt_m; cnt_++;
    if (dist < next) return;
    next = dist + 50;
    if (n == N) { for (int i = 1; i < N; i++) { d[i - 1] = d[i]; a[i - 1] = a[i]; } n--; }
    d[n] = dist; a[n++] = sum_ / cnt_;
    sum_ = 0; cnt_ = 0;
  }
  float gps() const {
    if (n < 5) return NAN;
    float md = 0, ma = 0, sdd = 0, sda = 0;
    for (int i = 0; i < n; i++) { md += d[i] / n; ma += a[i] / n; }
    for (int i = 0; i < n; i++) { sdd += (d[i] - md) * (d[i] - md); sda += (d[i] - md) * (a[i] - ma); }
    return sdd > 0 ? fminf(15.0f, fmaxf(-15.0f, 100 * sda / sdd)) : NAN;
  }
};

// ---------------------------------------------------------------- speed advice
// quick  the speed that ends a long trip soonest once charging time counts: going faster saves driving time but
//        costs energy that has to be charged again at CHARGE_KW. Minutes per km are lowest where
//        2 K v^3 = charge power + auxiliaries + R. CHARGE_KW is an assumption: no powerful fast charge is recorded yet.
// far    the speed that uses the least energy per km with the present heater
// cap    the speed at which the battery power on this slope would take the weakest cell down to CELL_FLOOR_MV
// The formula is fitted on drives up to about 90 km/h; above that it is an extrapolation.
static const float CHARGE_KW = 20, CELL_FLOOR_MV = 3100, CELL_MV_PER_KW = 16, SLOPE_WH = 51;  // Wh/km per %
struct Advice { float quick = NAN, far = NAN, cap = NAN, best = NAN, cap_kw = NAN; bool held = false, saving = false; };

struct CellCap {     // how much power the weakest cell can give, from its voltage and the power at that moment
  float v0 = NAN;
  void add(float mv, float kw) {
    if (!(mv > 1000) || std::isnan(kw)) return;
    float v = mv + CELL_MV_PER_KW * kw;
    v0 = std::isnan(v0) ? v : v0 + (v - v0) * 0.3f;
  }
  float kw() const { return std::isnan(v0) ? NAN : fminf(80.0f, fmaxf(3.0f, (v0 - CELL_FLOOR_MV) / CELL_MV_PER_KW)); }
};

// With few gids left, more than about 20 kW kept up for a minute took cell 18 under 3.0 V in 11 of 21 cases
// (docs/reference/slope-speed.md), whatever a single voltage reading promised.
static const float LOW_GIDS = 80, LOW_GIDS_KW = 20;

static Advice advise(const Est &e, float slope, float cap_kw) {
  Advice a;
  if (e.g_last_ < LOW_GIDS) cap_kw = std::isnan(cap_kw) ? LOW_GIDS_KW : fminf(cap_kw, LOW_GIDS_KW);
  const float aux_w = std::isnan(e.aux_kw) ? OTHER_KW * 1000 : e.aux_kw * 1000;
  a.cap_kw = cap_kw;
  a.quick = fminf(120.0f, cbrtf((CHARGE_KW * 1000 + aux_w + ROAD_R * e.style) / (2 * ROAD_K * e.style)));
  a.far = fmaxf(30.0f, cbrtf((aux_w + ROAD_R * e.style) / (2 * ROAD_K * e.style)));
  a.best = a.quick;
  // Near the end of the battery the quickest speed is no use: from 35 km left down to 9, move towards thrift.
  if (e.km < 35) {
    const float thrift = fmaxf(50.0f, a.far), f = fmaxf(0.0f, (e.km - 9) / 26);
    a.best = thrift + (a.quick - thrift) * f;
    a.saving = true;
  }
  if (!std::isnan(cap_kw)) {
    const float hill = std::isnan(slope) ? 0 : slope * SLOPE_WH;
    a.cap = 130;
    while (a.cap > 30 && ((e.style * Est::road(a.cap) + hill) * a.cap + aux_w) / 1000 > cap_kw) a.cap -= 1;
    if (a.cap < a.best) { a.best = fmaxf(50.0f, a.cap);   // slower than 50 would be a hazard: the kW figure says the rest
      a.held = true; a.saving = false; }
  }
  return a;
}

static Est est;
static Trip trip;
static Slope slope;
static CellCap cell_cap;

}  // namespace leaf_range
