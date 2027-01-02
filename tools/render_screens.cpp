// Draws the logger's screens on a PC from a recorded drive (see render_screens.sh).
// stdin: "boot s v_kmh batt_kw motor_kw climate_kw gids cell_mv cell_no alt_m soc ah" once a second; nan = unknown.
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>
#include "leaf_ui.h"
using namespace leaf_ui;
static void save(const std::string &f) {
  FILE *o = fopen(f.c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", W, H);
  for (int i = 0; i < W * H; i++) { int p = px[i]; uint8_t c[3] = {(uint8_t) ((p >> 11) * 255 / 31), (uint8_t) ((p >> 5 & 63) * 255 / 63), (uint8_t) ((p & 31) * 255 / 31)}; fwrite(c, 1, 3, o); }
  fclose(o);
}
int main(int argc, char **argv) {   // OUTDIR SECOND...
  std::vector<uint16_t> a(W * H), c(W * H); std::vector<RingPx> r(RING_MAX);
  px = a.data(); back = c.data(); ring_px = r.data(); init();
  fprintf(stderr, "ring %d px\n", ring_n);
  leaf_range::Est e; leaf_range::Trip t; leaf_range::Slope sl; leaf_range::CellCap cc; Model m; m.est = &e; m.trip = &t;
  long b; int s, no, n = 0; float v, k, mk, cl, g, mv, al, soc, ah, last = 0;
  const char *L[6] = {"Wi-Fi  -62 dBm, good", "SD card  2 files, 1.6 MB to send", "Car  1480 messages a second", "GPS  fixed, 9 satellites", "Box power  on", "Cloud  212 sent, 0 failed"};
  for (int i = 0; i < 6; i++) { snprintf(m.lines[i].text, 40, "%s", L[i]); m.lines[i].state = i == 1 ? 2 : 1; }
  snprintf(m.version, sizeof(m.version), "2027.01.02");
  while (scanf("%ld %d %f %f %f %f %f %f %d %f %f %f", &b, &s, &v, &k, &mk, &cl, &g, &mv, &no, &al, &soc, &ah) == 12) {
    leaf_range::In in{v, k, mk, cl, NAN, g, mv, soc};
    e.step(in, 1); t.step(e, v, 1); sl.step(v, al, 1);
    if (mv != last) { cc.add(mv, e.batt_kw); last = mv; }
    m.car_on = true; m.v_kmh = v; m.v_dash = v * 1.12f; m.slope = sl.percent(); m.gids = g; m.soc = soc; m.cap_ah = ah; m.cell_mv = mv; m.cell_no = no;
    m.advice = leaf_range::advise(e, m.slope, cc.kw()); n++;
    if (getenv("TRACE") && n % 90 == 0) printf("%.1f km  v %.0f  slope %.1f  drive %.1f  left %.0f km  cap %.0f kW  best %.0f quick %.0f far %.0f %s\n", t.km, v, m.slope, e.drive_kw, e.km, m.advice.cap_kw, m.advice.best, m.advice.quick, m.advice.far, e.weak ? "WEAK" : "");
    if (const char *from = getenv("PLAY")) {   // PLAY=second: 20 pictures a second, each page for 3 s, sliding between them
      int q = n - atoi(from);
      if (q >= 0 && q < N_PAGES * 3) {
        static std::vector<uint16_t> old(W * H);
        for (int k = 0; k < 20; k++) {
          static int f = 0;
          if (k % 2 == 0) draw(m, (Page) (q / 3));
          std::vector<uint16_t> now = a;
          static const int OFF[4] = {200, 110, 50, 14};
          int st = (q % 3) * 20 + k;
          if (q >= 3 && st < 4) for (int y = 0; y < H; y++) { memcpy(&a[y * W], &old[y * W + W - OFF[st]], OFF[st] * 2); memcpy(&a[y * W + OFF[st]], &now[y * W], (W - OFF[st]) * 2); }
          char name[32]; snprintf(name, sizeof(name), "/p%04d.ppm", f++);
          save(std::string(argv[1]) + name);
          a = now;
        }
        if (q % 3 == 2) old = a;
      }
    }
    for (int i = 2; i < argc; i++) if (atoi(argv[i]) == n)
      for (int p = 0; p < N_PAGES; p++) { for (int q = 0; q < 12; q++) draw(m, (Page) p); save(std::string(argv[1]) + "/s" + argv[i] + "_" + std::to_string(p) + ".ppm"); }
  }
}
