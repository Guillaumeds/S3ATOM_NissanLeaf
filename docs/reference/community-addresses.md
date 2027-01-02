# Addresses published by others for the 2013-2017 Leaf (AZE0)

Searched on 1 and 2 January 2027: GitHub projects and the Leaf forums. The car is a 2016 AZE0 with a 30 kWh battery, so
sources tested on that model come first. "Our recordings" says whether the address holds on **this** car.

No source is a complete, verified list. Each project says which of its own entries are guesses, and they copy from
each other, so the same entry in three projects is often one observation. We trust an address once our own
recordings agree.

## Sources

| Source | Tested on | Worth |
|---|---|---|
| [LeafDash](https://github.com/chamnit/LeafDash) | **2017, 30 kWh** | Closest car. Rates its own confidence per reading |
| [luca-mifsud: AZE0 30 kWh messages](https://github.com/luca-mifsud/Nissan-LEAF-AZE-0-30-kWh-and-Hyundai-KONA-Electric-2019-CAN-Bus-Messages) | **AZE0, 30 kWh** | Short list, calibrated with a sniffer and a Bosch diagnostic tool. No licence stated: link, don't copy |
| [OBDb/Nissan-Leaf](https://github.com/OBDb/Nissan-Leaf) | Mixed years, filtered by year | Longest list of questions per control unit (CC BY-SA 4.0) |
| [dalathegreat/leaf_can_bus_messages](https://github.com/dalathegreat/leaf_can_bus_messages) | ZE0, AZE0, ZE1 files | The base for broadcast messages (doors, lights, indicators). In `third_party/` |
| [OVMS](https://github.com/openvehicles/Open-Vehicle-Monitoring-System-3/tree/master/vehicle/OVMS.V3/components/vehicle_nissanleaf) | 24, 30, 40, 62 kWh | In `third_party/`. [PR 1609](https://github.com/openvehicles/Open-Vehicle-Monitoring-System-3/pull/1609) fixes EV-CAN decodes, which our cable can't reach |
| [Battery-Emulator PR 3017](https://github.com/dalathegreat/Battery-Emulator/pull/3017) | Batteries on a bench | Position of both battery currents |
| [furdog/leaf_can_filter](https://github.com/furdog/leaf_can_filter) | 2012 ZE0, some AZE0 24 kWh | Notes on charger states |
| [ukoda/NissanLeafCANData](https://github.com/ukoda/NissanLeafCANData) | **2015 and 2017 AZE0** | About 160 recordings by danjulio (CC0), one labelled action per file. No decodes, but the best check there is for doors, lights, wipers, climate and charging |
| [mynissanleaf.com: LEAF CANbus decoding](https://mynissanleaf.com/threads/leaf-canbus-decoding-open-discussion.4131/) | Mostly 2011-2013 | Where most of the above began. Pages 19-24 read on 2 January 2027 (posts 555-700). Mostly EV-CAN, which our cable can't reach. New for us: the names in Nissan's navigation software (post 700). The separate Car-CAN thread has no signal definitions |
| leafinfo (git.uninsane.org/java/leafinfo) | 2011-2017 per its summary | Refuses automated reading: not read |

## Confirmed on this car

| Address | Meaning | Published by | Our recordings |
|---|---|---|---|
| LBC `79B` `21 01` bytes 8-11 | Battery current, / 1024 A | LeafDash | **Yes.** LeafDash found the first value 1.36 x the second on a 2017 30 kWh car and uses the second. Ours is 1.37 x, found separately |
| LBC `21 01` bytes 20-21, 22-23, 31-33, 35-37 | Pack voltage, 12 V, SOC, Ah | OBDb (to 2017), LeafDash | Yes |
| LBC `21 02`, `21 03`, `21 04` | Cells, highest and lowest cell, temperatures | OBDb, OVMS | Yes |
| Meter `743` `21 01` bytes 9-11 | Odometer, km | OBDb, luca-mifsud | **Yes, new:** all 108 answers equal `0x5C5` |
| VCM `797` `22 11 02` | Speed, whole km/h | OBDb, luca-mifsud | Yes |
| VCM `22 12 1A` | Speed, / 10 km/h | OBDb | **Yes, new:** median difference 0.0 from `0x284`, correlation 0.998 (48 answers, up to 48 km/h) |
| VCM `22 11 03` | 12 V, / 12.5 V | OBDb | Yes |
| VCM `22 11 28` | Motor torque asked for, / 64 Nm, signed | OBDb | Yes. luca-mifsud lists it as the brake: wrong here |
| VCM `22 11 46` | Motor power, x 40 W | OBDb | In drive only, 0 in regen |
| VCM `22 11 51` | Climate power, x 250 W | OBDb, LeafDash | Yes |
| VCM `22 11 56` | Gear | OBDb | Yes |
| VCM `22 11 5D` | Outside temperature, / 2 - 40 °C | LeafDash | Yes |
| `0x284` bytes 4-5, `0x5B3` gids, `0x5C5` odometer | Broadcast | LeafDash, dalathegreat | Yes |
| `0x385` bytes 2-5 | Tyre pressures, / 4 psi | LeafDash ("not working yet" on its 2017) | Works here. Byte 3 is front left |
| `0x5C5` byte 0, `0x358`, `0x60D` | Parking brake, indicators, doors | dalathegreat | See [address-audit.md](address-audit.md) |

## Published, but different on this car

| Address | Published as | This car |
|---|---|---|
| VCM `22 11 06` | Air con on/off, one byte (OBDb) | Two bytes that vary (`00B0`, `016E`, ...). Meaning open |
| VCM `22 11 4E` | Charge mode (OBDb) | 0, 2 and 3 seen, 2 and 3 only when standing still. For the charge mode use `0x510` byte 1 bits 2-0, which is confirmed |
| VCM `22 11 0F` | Rear heater (OBDb) | A second 12 V reading, see [signal-status.md](signal-status.md) |
| `0x260` | Motor power | A dash gauge |
| `0x292` byte 3 | 12 V | Not the 12 V voltage |

## Published, and not recorded by us yet

Each is a read request to a unit that already answers. The firmware of 2 January 2027 asks `22 12 48`, `12 61`, `12 62` and LBC `21 61`;
the rest would have to be added before they can be checked.

| Address | Meaning | Published by | Why it matters |
|---|---|---|---|
| VCM `22 12 48` | Battery current, / 2 A, signed | OBDb; luca-mifsud (30 kWh car) | A third, independent reading of battery current |
| VCM `22 12 54`, `22 12 55` | Motor torque (/ 64 Nm), motor rpm | OBDb; luca-mifsud for the torque | Check on motor power |
| VCM `22 12 61`, `22 12 62` | Air con (x 50 W), heater (x 250 W) | OBDb | Splits heater from air con, finer steps |
| LBC `21 61` | Hx and state of health, / 100 % | OBDb, LeafDash | Exact health instead of whole % |
| ABS `740` `22 11 02`-`05` | Speed of each wheel | OBDb | Our ABS unit refused `21 01` but may answer these |
| ABS `22 12 08`, `22 12 09` | Steering angle (/ 10), brake pressure (/ 1.536) | OBDb; luca-mifsud for the pressure | How much braking is not regen |
| Meter `743` `21 19` | Odometer, whole km | LeafDash | Not needed, `21 01` works |

Recorded only with the plug out, so still to check during a charge: VCM `22 12 34` (plug) and `22 12 36`
(charge power, x 100 W).
