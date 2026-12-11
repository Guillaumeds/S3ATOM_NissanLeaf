// Log file format (one file on the SD card = one "segment", uploaded whole to leaf.briefbudget.com).
// Plain C++ without ESP-IDF, so it can be tested on a PC (tools/test_logfmt.sh) against the decoders in
// tools/leaflog.py and worker/src/leaflog.js. All numbers little-endian.
//
// Header, 32 bytes:
//   "LEAFLOG1"  8 bytes
//   u32 file_id   random, makes the cloud name unique even if the card's file numbers start over
//   u32 start_ms  logger clock (ms since power-on) at the first record
//   u32 start_unix  UTC seconds at start_ms, 0 = not known yet (see record F5)
//   u32 boot_id   random per power-on: files of one drive share it
//   8 bytes reserved (0)
// Records, one byte of type first:
//   00..EF  CAN frame of table entry n (n = that byte), then u8 mask: bit i = data byte i changed since
//           the previous frame of this entry (all bytes are 0 before the first), then the changed bytes
//   F0                time + 1 ms
//   F1 u8 n           time + n ms
//   F2 u32 ms         time = ms (logger clock)
//   F3 u32 id u8 dlc  new table entry (next free number, from 0); id bit 31 = extended 29-bit ID
//   F4 u8 len ...     GPS fix (struct Gps below, len = its size; a decoder skips what it doesn't know)
//   F5 u32 unix u32 ms  wall clock: at logger time ms it was unix seconds UTC
//   F6 u32 lost       CAN frames lost so far this power-on (receive queue or buffer full)
// A file cut off by a power loss just ends mid-record; decoders stop there.
// Size: ~4-6 bytes per CAN frame (most frames change 1-3 bytes), ~10 KB/s on the Leaf at ~1800 frames/s.
#pragma once
#include <cstdint>
#include <cstring>

namespace leaf_logfmt {

static const int HEADER_SIZE = 32;
static const int MAX_ENTRIES = 240;
static const int MAX_RECORD = 16;  // longest record the encoder writes at once (F3 is 6, CAN is 10)

#pragma pack(push, 1)
struct Gps {
  int32_t lat_e7, lon_e7;   // degrees x 1e7
  int32_t alt_cm;
  uint16_t speed_cms;       // cm/s
  uint16_t course_cdeg;     // degrees x 100
  uint8_t sats, fix;        // satellites used, GGA fix quality (0 = no fix)
  uint8_t hdop_d;           // HDOP x 10, 255 = unknown
  uint8_t snr;              // mean C/N0 of the 4 strongest satellites, dB-Hz
};
#pragma pack(pop)

static inline uint8_t *put32_(uint8_t *p, uint32_t v) {
  p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
  return p + 4;
}

// Writes records into a caller-supplied buffer (at least MAX_RECORD bytes, or sizeof(Gps) + 2 for gps()):
// every call returns the number of bytes written. State is per file: call header() to start one.
class Encoder {
 public:
  int header(uint8_t *out, uint32_t file_id, uint32_t start_ms, uint32_t start_unix, uint32_t boot_id) {
    memset(out, 0, HEADER_SIZE);
    memcpy(out, "LEAFLOG1", 8);
    put32_(out + 8, file_id);
    put32_(out + 12, start_ms);
    put32_(out + 16, start_unix);
    put32_(out + 20, boot_id);
    n_ = 0;
    memset(idx_of_, 0, sizeof(idx_of_));
    t_ms_ = start_ms;
    started_ = false;
    return HEADER_SIZE;
  }

  bool table_full() const { return n_ >= MAX_ENTRIES; }

  // time, then (if new) the table entry: call before frame()/gps() with the record's time
  int time(uint8_t *out, uint32_t ms) {
    uint8_t *p = out;
    uint32_t d = ms - t_ms_;
    if (!started_ || d > 255) {
      *p++ = 0xF2;
      p = put32_(p, ms);
      started_ = true;
    } else if (d == 1) {
      *p++ = 0xF0;
    } else if (d > 1) {
      *p++ = 0xF1;
      *p++ = (uint8_t) d;
    }
    t_ms_ = ms;
    return p - out;
  }

  // CAN frame at the current time. Returns 0 (nothing written) if the table is full: start a new file.
  int frame(uint8_t *out, uint32_t id, uint8_t dlc, const uint8_t *data) {
    if (dlc > 8) dlc = 8;
    int e = find_(id, dlc);
    uint8_t *p = out;
    if (e < 0) {
      if (n_ >= MAX_ENTRIES) return 0;
      e = n_++;
      ent_id_[e] = id;
      ent_dlc_[e] = dlc;
      memset(prev_[e], 0, 8);
      if (id < 2048) idx_of_[id] = e + 1;
      *p++ = 0xF3;
      p = put32_(p, id);
      *p++ = dlc;
    }
    *p++ = (uint8_t) e;
    uint8_t *mask = p++;
    *mask = 0;
    for (int i = 0; i < dlc; i++) {
      if (data[i] != prev_[e][i]) {
        *mask |= 1 << i;
        *p++ = data[i];
        prev_[e][i] = data[i];
      }
    }
    return p - out;
  }

  int gps(uint8_t *out, const Gps &g) {
    out[0] = 0xF4;
    out[1] = sizeof(Gps);
    memcpy(out + 2, &g, sizeof(Gps));
    return 2 + sizeof(Gps);
  }

  int clock(uint8_t *out, uint32_t unix_s, uint32_t ms) {
    out[0] = 0xF5;
    put32_(out + 1, unix_s);
    put32_(out + 5, ms);
    return 9;
  }

  int lost(uint8_t *out, uint32_t n) {
    out[0] = 0xF6;
    put32_(out + 1, n);
    return 5;
  }

 private:
  int find_(uint32_t id, uint8_t dlc) const {
    if (id < 2048) {
      int e = idx_of_[id] - 1;
      if (e >= 0 && ent_dlc_[e] == dlc) return e;
    }
    for (int e = 0; e < n_; e++)
      if (ent_id_[e] == id && ent_dlc_[e] == dlc) return e;
    return -1;
  }

  int n_{0};
  bool started_{false};
  uint32_t t_ms_{0};
  uint8_t idx_of_[2048];  // first entry of a standard ID, + 1 (0 = none)
  uint32_t ent_id_[MAX_ENTRIES];
  uint8_t ent_dlc_[MAX_ENTRIES];
  uint8_t prev_[MAX_ENTRIES][8];
};

}  // namespace leaf_logfmt
