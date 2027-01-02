// Small drawing kit for the 320 x 240 screen: smooth (anti-aliased) text, shapes, glows and the logo, into a 16-bit
// picture in memory. Plain C++, so tools/render_screens.sh draws the very same pixels on a PC.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "leaf_art.h"

namespace leaf_gfx {

static const int W = 320, H = 240;
struct Rgb { uint8_t r, g, b; };
static inline uint16_t to565(Rgb c) { return (uint16_t) ((c.r & 0xF8) << 8 | (c.g & 0xFC) << 3 | c.b >> 3); }
static inline Rgb mix(Rgb a, Rgb b, float t) {
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  return {(uint8_t) (a.r + (b.r - a.r) * t), (uint8_t) (a.g + (b.g - a.g) * t), (uint8_t) (a.b + (b.b - a.b) * t)};
}

static uint16_t *px = nullptr;   // W x H, the picture being drawn

// a 0..255
static inline void dot(int x, int y, Rgb c, int a) {
  if (a <= 0 || (unsigned) x >= (unsigned) W || (unsigned) y >= (unsigned) H) return;
  uint16_t &p = px[y * W + x];
  if (a >= 255) { p = to565(c); return; }
  int r = (p >> 11) << 3, g = ((p >> 5) & 63) << 2, b = (p & 31) << 3;
  r |= r >> 5; g |= g >> 6; b |= b >> 5;
  p = to565({(uint8_t) (r + (c.r - r) * a / 255), (uint8_t) (g + (c.g - g) * a / 255), (uint8_t) (b + (c.b - b) * a / 255)});
}

static inline uint8_t nib(uint32_t at, int w, int x, int y) {
  uint8_t v = leaf_art::DATA[at + y * ((w + 1) >> 1) + (x >> 1)];
  return x & 1 ? v & 15 : v >> 4;
}

// the sticker's chrome, top (0) to bottom (1)
static Rgb chrome(float t) {
  static const struct { float at; Rgb c; } S[] = {{0, {255, 255, 255}}, {.45f, {195, 200, 205}}, {.5f, {111, 118, 126}},
                                                   {.56f, {154, 161, 168}}, {1, {241, 243, 245}}};
  for (int i = 1; i < 5; i++)
    if (t <= S[i].at) return mix(S[i - 1].c, S[i].c, (t - S[i - 1].at) / (S[i].at - S[i - 1].at));
  return S[4].c;
}

// ---------------------------------------------------------------- text (UTF-8)
enum Align { LEFT, CENTER, RIGHT };
static uint16_t next_char(const char *&s) {
  uint8_t c = *s++;
  if (c < 0x80) return c;
  if ((c & 0xE0) == 0xC0 && *s) return (uint16_t) ((c & 31) << 6 | (*s++ & 63));
  if ((c & 0xF0) == 0xE0 && s[0] && s[1]) { uint16_t v = (uint16_t) ((c & 15) << 12 | (s[0] & 63) << 6 | (s[1] & 63)); s += 2; return v; }
  return '?';
}
static const leaf_art::Glyph *glyph(const leaf_art::Font &f, uint16_t c) {
  for (int i = 0; i < f.n; i++) if (f.g[i].code == c) return &f.g[i];
  return nullptr;
}
static int width(const leaf_art::Font &f, const char *s) {
  int w = 0;
  while (*s) { const leaf_art::Glyph *g = glyph(f, next_char(s)); if (g) w += g->adv; }
  return w;
}
// y = baseline. Returns the x after the text. metal: chrome shading instead of c.
static int text(const leaf_art::Font &f, int x, int y, const char *s, Rgb c, Align al = LEFT, bool metal = false) {
  if (al != LEFT) { int w = width(f, s); x -= al == CENTER ? w / 2 : w; }
  while (*s) {
    const leaf_art::Glyph *g = glyph(f, next_char(s));
    if (g == nullptr) continue;
    for (int j = 0; j < g->h; j++) {
      Rgb k = metal ? chrome(0.5f + (g->y + j + f.px * 0.27f) / (f.px * 0.95f)) : c;
      for (int i = 0; i < g->w; i++) {
        int a = nib(g->at, g->w, i, j);
        if (a) dot(x + g->x + i, y + g->y + j, k, a * 17);
      }
    }
    x += g->adv;
  }
  return x;
}

// ---------------------------------------------------------------- shapes
static float box_dist(float x, float y, float w, float h, float r) {  // distance to a rounded box centred on 0, < 0 inside
  float qx = fabsf(x) - w / 2 + r, qy = fabsf(y) - h / 2 + r;
  float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, in = qx > qy ? qx : qy;
  return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}
static void panel(int x, int y, int w, int h, float r, Rgb fill, int a = 255) {
  for (int j = 0; j < h; j++) {
    bool edge = j < r || j >= h - r;
    for (int i = 0; i < w; i++) {
      if (!edge && i >= r && i < w - r) { dot(x + i, y + j, fill, a); continue; }
      float d = box_dist(i + .5f - w / 2.0f, j + .5f - h / 2.0f, w, h, r);
      if (d < .5f) dot(x + i, y + j, fill, (int) (a * (d < -.5f ? 1 : .5f - d)));
    }
  }
}
static void outline(int x, int y, int w, int h, float r, Rgb c, int a = 255) {
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      if (j > r && j < h - r - 1 && i == 2) i = w - 2;
      float d = fabsf(box_dist(i + .5f - w / 2.0f, j + .5f - h / 2.0f, w, h, r) + .6f);
      if (d < 1.1f) dot(x + i, y + j, c, (int) (a * (1.1f - d > 1 ? 1 : 1.1f - d)));
    }
}
static void disc(float cx, float cy, float r, Rgb c, int a = 255) {
  for (int y = (int) (cy - r - 1); y <= (int) (cy + r + 1); y++)
    for (int x = (int) (cx - r - 1); x <= (int) (cx + r + 1); x++) {
      float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r;
      if (d < .5f) dot(x, y, c, (int) (a * (d < -.5f ? 1 : .5f - d)));
    }
}
static void glow(float cx, float cy, float r, Rgb c, int a) {   // soft round light
  for (int y = (int) (cy - r); y <= (int) (cy + r); y++)
    for (int x = (int) (cx - r); x <= (int) (cx + r); x++) {
      float d = ((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (r * r);
      if (d < 1) dot(x, y, c, (int) (a * (1 - d) * (1 - d)));
    }
}
// horizontal bar with round ends; the filled part shades from c0 to c1
static void bar(int x, int y, int w, int h, float fill, Rgb c0, Rgb c1, Rgb track) {
  panel(x, y, w, h, h / 2.0f, track);
  int n = (int) (w * (fill < 0 ? 0 : fill > 1 ? 1 : fill));
  if (n < h) { if (fill <= 0) return; n = h; }
  for (int j = 0; j < h; j++)
    for (int i = 0; i < n; i++) {
      float d = box_dist(i + .5f - n / 2.0f, j + .5f - h / 2.0f, n, h, h / 2.0f);
      if (d < .5f) dot(x + i, y + j, mix(c0, c1, (float) i / w), (int) (255 * (d < -.5f ? 1 : .5f - d)));
    }
}
static void triangle(float x0, float y0, float x1, float y1, float x2, float y2, Rgb c, int a = 255) {
  float xs = fminf(x0, fminf(x1, x2)), xe = fmaxf(x0, fmaxf(x1, x2)), ys = fminf(y0, fminf(y1, y2)), ye = fmaxf(y0, fmaxf(y1, y2));
  auto side = [](float ax, float ay, float bx, float by, float x, float y) {
    float l = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
    return l < .01f ? 0 : ((bx - ax) * (y - ay) - (by - ay) * (x - ax)) / l;
  };
  float s = side(x0, y0, x1, y1, x2, y2) < 0 ? -1 : 1;
  for (int y = (int) ys - 1; y <= (int) ye + 1; y++)
    for (int x = (int) xs - 1; x <= (int) xe + 1; x++) {
      float d = fminf(s * side(x0, y0, x1, y1, x, y), fminf(s * side(x1, y1, x2, y2, x, y), s * side(x2, y2, x0, y0, x, y))) + .5f;
      if (d > 0) dot(x, y, c, (int) (a * (d > 1 ? 1 : d)));
    }
}

// ---------------------------------------------------------------- the round gauge
// The angle of every pixel near the ring is worked out once, so a frame only has to colour them.
struct RingPx { int16_t x, y; uint8_t core, halo; uint16_t at; };   // at: 0..1000 along the 270 degree sweep
static RingPx *ring_px = nullptr;
static int ring_n = 0;
static const int RING_MAX = 22000;
static void ring_init(float cx, float cy, float r, float w) {
  ring_n = 0;
  const float halo = 9;
  for (int y = (int) (cy - r - halo); y <= (int) (cy + r + halo); y++)
    for (int x = (int) (cx - r - halo); x <= (int) (cx + r + halo); x++) {
      float dx = x - cx, dy = y - cy, rr = sqrtf(dx * dx + dy * dy);
      float d = fabsf(rr - (r - w / 2)) - w / 2;
      if (d > halo) continue;
      float deg = atan2f(dy, dx) * 57.29578f - 135;            // starts bottom left, runs clockwise
      while (deg < 0) deg += 360;
      if (deg > 270) continue;
      float core = d < -.5f ? 1 : d > .5f ? 0 : .5f - d;
      float g = d <= 0 ? 1 : 1 - d / halo;
      if (ring_n < RING_MAX)
        ring_px[ring_n++] = {(int16_t) x, (int16_t) y, (uint8_t) (core * 255), (uint8_t) (g * g * 110), (uint16_t) (deg / .27f)};
    }
}
// lit from a to b (0..1000), shading c0 to c1 away from a
static void ring(float from, float to, Rgb c0, Rgb c1, Rgb track) {
  float lo = fminf(from, to), hi = fmaxf(from, to), span = fabsf(to - from);
  for (int i = 0; i < ring_n; i++) {
    const RingPx &p = ring_px[i];
    float e = fminf(p.at - lo, hi - p.at) / 2.5f + .5f;       // soft ends
    if (e > 1) e = 1;
    if (p.core) dot(p.x, p.y, track, p.core);
    if (e > 0 && span > 1) {
      Rgb c = mix(c0, c1, fabsf(p.at - from) / span);
      int k = p.core > p.halo ? p.core : p.halo;
      dot(p.x, p.y, c, (int) (k * e));
    }
  }
}
static void ring_mark(float cx, float cy, float r, float w, float at, Rgb c) {   // a tick across the ring
  float a = (135 + at * .27f) / 57.29578f, s = sinf(a), k = cosf(a);
  for (float t = r - w - 3; t <= r + 3; t += .5f) disc(cx + k * t, cy + s * t, 1.1f, c, 150);
}

// ---------------------------------------------------------------- the logo pieces
// show(i, j) says how much of a pixel is visible (0..1), shine(i, j) adds white (0..1)
template<typename F, typename G>
static void image(const leaf_art::Image &m, int x, int y, float glow_a, Rgb glow_c, F show, G shine) {
  for (int j = 0; j < m.h; j++) {
    Rgb k = chrome((j - 12.0f) / (m.h - 24));
    for (int i = 0; i < m.w; i++) {
      int c = nib(m.core, m.w, i, j), g = nib(m.glow, m.w, i, j);
      if (!c && !g) continue;
      float v = show(i, j);
      if (v <= 0) continue;
      if (g) dot(x + i, y + j, glow_c, (int) (g * 17 * glow_a * v));
      if (c) dot(x + i, y + j, mix(k, {255, 255, 255}, shine(i, j)), (int) (c * 17 * v));
    }
  }
}

}  // namespace leaf_gfx
