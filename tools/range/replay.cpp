// stdin: "drive sec v batt_kw climate_kw other_kw soc gids" once a second -> the same plus km this way, km steady, Wh/km
#include <cstdio>
#include "range_formula.h"
int main() {
  range_formula::Range r;
  int drive = -1, d, s;
  float v, b, c, o, q, g;
  while (scanf("%d %d %f %f %f %f %f %f", &d, &s, &v, &b, &c, &o, &q, &g) == 8) {
    if (d != drive) { r = range_formula::Range(); drive = d; }
    r.step(v, b, c, o, q, 1);
    printf("%d %d %.2f %.2f %.2f %.2f %.1f %.0f %.2f %.2f %.1f\n", d, s, v, b, c, o, q, g, r.km_this_way(),
           r.km_steady(60 / 1.12f, false), r.wh_km_this_way());
  }
}
