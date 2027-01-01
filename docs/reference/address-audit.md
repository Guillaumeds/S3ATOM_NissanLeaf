# Address audit, 1 January 2027

Every address the logger decodes, checked against something independent: 539 recorded files from 11 to
31 December 2026 (drives, charging, parked), the car's other control units, GPS, and open-source decoders.
"Confirmed" below means two independent readings agreed on this car. The per-signal result is also in the
Status column of [leaf-database.md](leaf-database.md).

**Fixed in the logger and the decoder right after this audit**, and the database was decoded again from the raw
files. One thing keeps the old figures: status reports (`status` table) from firmware 2026.12.18.64 and older. In
those, multiply `batt_kw` by 0.730, halve `climate_kw`, and don't use `kw`.

## Was wrong, and used by us

| What | We used | Right | Effect |
|---|---|---|---|
| Battery current, LBC `21 01` | bytes 2-5 / 1024 | **bytes 8-11 / 1024** | All battery current, power and energy figures were 37 % too high. Multiply old ones by 0.730 |
| Heater + air-con power, `0x510` | byte 3 & 0x7F, x 0.25 kW | **(byte 3 >> 1) & 0x3F, x 0.25 kW** | Reads double. Halve old figures |
| Gids, `0x5BC` | every frame | **only frames with byte 5 bit 4 = 0**, or `0x5B3` bytes 4-5 | Half the samples are a constant 375 (the size when new), so averages are wrong |
| Motor power, `0x260` | as kW | **torque x speed**: `0x180` x 0.305 Nm x `0x176` rpm x 2 pi / 60 | `0x260` is a dash gauge: 1.3 x real power in drive, 3.5 x in regen |
| 12 V battery, `0x292` byte 3 | / 10 V | **LBC `21 01` bytes 22-23 / 1000 V** | `0x292` stays near 12.8 while the real voltage moves 11.9-14.4 V |
| Steering angle, `0x002` | bytes 0-1, high byte first, unsigned | **low byte first, signed, / 10 degrees** | Stored values are meaningless |
| Battery temperature, `0x5BC` byte 3 and `0x5B3` byte 0 | degrees | **LBC `21 04`** | Only a three-step gauge level |
| Pack size, `0x5BC` `LB_New_Full_Capacity` | Wh | nothing | 24 kWh layout, gives 330-1450 Wh here |

## Why the first battery current is wrong

The battery answers with two current values. They move together: the second is 0.730 x the first on every day
recorded. So only one can be in real amps.

**Test: motor power.** Motor torque (`0x180`, which matches the VCM's `22 11 28` in Nm) times motor speed gives
mechanical power without using the battery at all. The torque scale was checked separately: fitted to how the car
accelerates, it gives a mass of 1,679 kg, about what a Leaf with a driver weighs. Battery power below has the heater and
0.4 kW for the 12 V system taken off.

| | Motor power | n | Efficiency with the first value | Efficiency with the second value |
|---|---|---|---|---|
| Driving | 3-8 kW | 5,725 | 62 % | 87 % |
| Driving | 8-15 kW | 4,915 | 66 % | 91 % |
| Driving | 15-25 kW | 1,894 | 67 % | 93 % |
| Driving | 25-60 kW | 297 | 68 % | 93 % |
| Slowing down | 3-8 kW | 3,450 | **117 %** | 90 % |
| Slowing down | 8-15 kW | 1,558 | **122 %** | 91 % |
| Slowing down | 15-40 kW | 328 | **124 %** | 91 % |

With the first value the battery would receive more power than the motor makes, which is impossible.

**Test: charge used.** Over the drives the first value adds up to 161 Ah, the second to 118 Ah. The battery's own
state of charge says 113 Ah.

**Test: home charging.** The first value gives 2.2-2.5 kW into the battery, the second 1.6-1.8 kW. The second fits
a 3-pin plug better.

**Why we got it wrong.** On 12 December the first value was "confirmed" against the heater power in `0x510`. That
figure reads double, so it pointed to the higher current.

What is still open: with the second value the battery supplies about 20 % more than the heater figure says. The
heater figure is the car's own estimate in 0.25 kW steps. Other open-source projects decode both current values
without saying which one is right (OVMS uses neither). One does: LeafDash, tested on a 2017 30 kWh car, found the
first value 1.36 x the second and uses the second ([community-addresses.md](community-addresses.md)). A clamp meter on the battery cable would be direct proof.

## Each fix stands without knowing the model year

None of the fixes uses the year,
the battery size or the chassis number. This is what each one rests on, all from this car's own recordings:

| Fix | Evidence |
|---|---|
| Battery current | Regen over 100 % efficient with the old value, at every power level. For the old value to be right, the torque scale would have to be 37 % low, and the car would then weigh about 2,300 kg. The charge used (Ah x SOC change) agrees too |
| Heater power | The VCM gives half the old figure (`22 11 51`). Parked, the battery would supply only 0.6 kW for every kW the old figure claims, which is impossible |
| Gids | Two frames agree (`0x5B3` and the filtered `0x5BC`). The other half of the samples never changes |
| Motor power | Torque equals the VCM's own torque, speed follows GPS, and battery power matches in both directions |
| 12 V | The battery controller and the VCM measure the same voltage |
| Steering angle | Follows the turn rate from GPS over 24,623 seconds of driving: correlation 0.93, against 0.00 for the old decoding. Positive = right. The scale gives a steering ratio of about 17:1, normal for a car |

## The car is a 2016 AZE0 with a 30 kWh battery

Settled on 1 January 2027: the owner read 2016 on the car's plate. The project was first told 2010, but the control
units had already answered like a later, UK-built car (30 kWh was sold in Europe from 2016).

| Evidence | 2010-2012 | What this car's units report |
|---|---|---|
| Chassis number from the VCM (`21 81`) | starts JN1 (Japan) | starts **SJN** (UK, where Leaf production began in 2013) |
| Motor turns per wheel turn (`0x176`) | 7.94 | **8.19** |
| `0x50A` length | 6 bytes | **8 bytes** ("only present in 2013+") |
| `0x54A` byte 1 | 00 | **80** ("80 in 2013+") |
| LBC `21 01` answer | 39 bytes after `61 01` (24 kWh) | **41 bytes** (30 kWh, per OVMS) |
| Gids when new (`0x5BC`) | no such frame on 24 kWh packs | **375** x 80 Wh = 30 kWh |
| Parking brake (owner, 1 Jan 2027) | electric switch | **by foot** |

What follows:

- **Battery health is 59 %, not 71 %.** Capacity is 46.9 Ah against about 80 Ah for a new 30 kWh pack (OVMS figure),
  which is also what the battery controller reports. The 71 % came from a 24 kWh pack's 66.2 Ah. Energy when full is
  about 17 kWh either way.
- Use the 2016 owner's manual and AZE0 / 30 kWh sources.
- Nissan's campaign for 30 kWh battery controllers that under-report capacity (PC630, bulletin NTB18-039, 2016-17
  cars, North America) could matter; whether this car needs or already has it is unknown. Here the capacity figure agrees with the charge
  counted over the drives, and cell 18 really does sag, so software alone does not explain the range.

The open `AZE0` database is used because its layouts match this car's frames in the tests above, not because of the year.

## Confirmed

| Source | Signals |
|---|---|
| LBC `21 01` | voltage 20-21 (equals the cells added up), 12 V supply 22-23, insulation 24-25, SOC 31-33 (equals `0x55B`), capacity 35-37 |
| Meter `743` `21 01` | bytes 9-11: odometer in km (108 of 108 answers equal `0x5C5`) |
| LBC `21 02` | 96 cells; also pack voltage in bytes 194-195. Bytes 196-197 (bus voltage) plausible |
| LBC `21 03` | highest cell 12-13, lowest cell 14-15, mV. Bytes 4-5: raw current sensor count |
| LBC `21 04` | temperatures in bytes 4, 7, 13; sensor 3 (byte 10) not fitted |
| LBC `21 05` | bytes 23-24, signed, 0.25 A: the second current value again |
| `0x176` | motor rpm, output rpm |
| `0x180` | motor torque, 0.305 Nm per count |
| `0x002` | steering angle, positive = right |
| `0x174`, `0x421` | gear |
| `0x284`, `0x354` | vehicle speed, 0.7 % below GPS. `0x280` and `0x355` are the dash speed, 2.8 % above GPS |
| `0x385` | tyre pressures; byte 3 = front left (18 Dec 2026). The other three positions are open |
| `0x510` byte 7, `0x54A` byte 7 | outside temperature |
| `0x55B` | SOC, insulation sensor |
| `0x5B3`, `0x5BC` | state of health, gids |
| `0x5C5` | odometer in km; parking brake (232,000 samples on, never while moving) |
| `0x358`, `0x60D` | indicators left and right: the steering wheel then turns that way |
| `0x60D` | driver, passenger, rear right door and boot open: never while moving. Which door is which is not tested by hand. Rear left is unclear: 8 % of its "open" samples are while moving |
| `0x625`, `0x54B` | lights, climate on/off (tests of 12-13 Dec 2026) |

VCM answers that decode as the open projects say: `22 11 02` speed, `12 1A` speed (/ 10 km/h), `11 03` 12 V (x 0.08), `11 28` torque (/ 64 Nm),
`11 46` motor power (x 40 W, drive only, 0 in regen), `11 51` climate power (x 0.25 kW), `11 56` gear, `11 5D` outside
temperature (/ 2 - 40). Plausible, nothing to compare with: `11 52` other 12 V loads (x 0.1 kW), `11 83` 12 V current
(/ 256 A), `12 03` fast charges (293) and `12 05` normal charges (3,831).

All 16 control units in `data/leaf/ecus.json` with a response address answered on it.

## Not confirmed

- About 110 broadcast signals have no independent reading to compare with (locks, lights, brake force, battery
  history in `0x5C0`, charge time). The open AZE0 database documents them, but some of its entries turned out wrong
  on this car, so they are marked "documented in the open AZE0 database, not yet confirmed on this car" in
  [leaf-database.md](leaf-database.md). None feeds the screen or an energy figure.
- `0x5A9` range / 10 = km follows the dash percentage, but nobody has compared it with the number on the dash.
- `0x5F9` clock: differs from UTC by another amount on other days. Use GPS time.
- LBC `21 01` bytes 28-29 ("Hx", 27.5): position as in OVMS, meaning not checked.
- LBC `21 03` bytes 8-11 and most of `21 05`: unknown.
- `22 12 48`, which an open project lists as battery current in 0.5 A steps, was never reached by the scan. It would
  be a third opinion.

## Sources

- OVMS Leaf code, in `third_party/ovms-vehicle_nissanleaf` (group 1 lengths per battery, gids, TPMS)
- [dalathegreat/leaf_can_bus_messages](https://github.com/dalathegreat/leaf_can_bus_messages), in `third_party/`
- [Battery-Emulator Leaf code](https://github.com/dalathegreat/Battery-Emulator) (0x5BC byte 5 bit 4, "only the
  30/40/62kWh packs have this mux") and its [PR 3017](https://github.com/dalathegreat/Battery-Emulator/pull/3017) (both currents)
- [OBDb/Nissan-Leaf](https://github.com/OBDb/Nissan-Leaf) and
  [py-nissan-leaf-obd-ble](https://pypi.org/project/py-nissan-leaf-obd-ble/) (VCM answers)
- [Nissan: 50,000th UK-built Leaf](https://europe.nissannews.com/releases/release-145215) (UK production from 2013, 30 kWh in 2016)
- [NTB18-039 / PC630](https://static.nhtsa.gov/odi/tsbs/2018/MC-10143139-9999.pdf) (30 kWh controller software)
