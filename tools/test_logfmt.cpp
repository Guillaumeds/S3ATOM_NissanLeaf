// Host test: random CAN traffic through the Encoder; writes the file and a text dump of what went in.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "leaf_logfmt.h"
int main(int argc, char **argv) {
  leaf_logfmt::Encoder *e = new leaf_logfmt::Encoder();
  std::vector<uint8_t> out(64 << 20);
  size_t n = 0;
  n += e->header(out.data(), 0x12345678, 1000, 1797000000, 0xABCD);
  FILE *ref = fopen(argv[2], "w");
  srand(7);
  uint32_t ms = 1000;
  uint8_t st[300][8] = {};
  for (int i = 0; i < 200000; i++) {
    int r = rand() % 100;
    if (r < 40) ms += 0; else if (r < 90) ms += 1; else if (r < 99) ms += rand() % 200; else ms += 1000 + rand() % 100000;
    uint32_t id = (rand() % 50) * 37 % 2048;
    if (rand() % 500 == 0) id = 0x80000000u | (rand() & 0x1FFFFFFF) % 3;  // some extended
    uint8_t dlc = (id == 0x5BC) ? (rand() % 2 ? 8 : 4) : 8 - (id % 5 == 0 ? 3 : 0);
    uint8_t *d = st[(id & 0xFFFF) % 300];
    int ch = rand() % 3;
    for (int k = 0; k < ch; k++) d[rand() % 8] = rand();
    n += e->time(out.data() + n, ms);
    int k = e->frame(out.data() + n, id, dlc, d);
    if (k == 0) { fprintf(stderr, "table full\n"); return 1; }
    n += k;
    fprintf(ref, "%u %X %d ", ms, id & 0x1FFFFFFF, id >> 31);
    for (int j = 0; j < dlc; j++) fprintf(ref, "%02X", d[j]);
    fprintf(ref, "\n");
    if (i % 1000 == 0) {
      leaf_logfmt::Gps g{-339000000, 184000000, 12345, 1389, 9000, 12, 1, 9, 41};
      n += e->time(out.data() + n, ms);
      n += e->gps(out.data() + n, g);
      n += e->clock(out.data() + n, 1797000000 + ms / 1000, ms);
    }
  }
  fclose(ref);
  FILE *f = fopen(argv[1], "wb");
  fwrite(out.data(), 1, n, f);
  fclose(f);
  printf("%zu bytes, %.2f per frame\n", n, n / 200000.0);
}
