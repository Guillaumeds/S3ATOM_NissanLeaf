# Source

- Upstream: https://github.com/openvehicles/Open-Vehicle-Monitoring-System-3, directory
  vehicle/OVMS.V3/components/vehicle_nissanleaf
- Commit: 230e2de9956b74dfb92371a4ce6de0aeeabc70b2
- Licence: MIT (project LICENSE copied; each source file carries the MIT notice). Copied unchanged: src/*, docs/index.rst.
- Use here: a working Leaf implementation to compare against: broadcast decoding (0x1DB, 0x55B, 0x5BC, 0x385 TPMS,
  0x5C5, 0x60D, ...), the LBC group polls (0x79B/0x7BB) and VCM reads (0x797/0x79A, service 0x22 DIDs 0x1203, 0x1205,
  0x1183, VIN 0x81), and the list of other diagnostic ID pairs in the header comment.
- Note: OVMS maps 0x385 bytes 2/3/4/5 to FL/FR/RR/RL. On this car the car's own display showed the front-left tyre
  low while byte 3 was the low one (18 Dec 2026), so the mapping on this car differs (TPMS sensor IDs are registered
  per wheel position and can be swapped when wheels are rotated).
