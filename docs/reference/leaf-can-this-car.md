# CAN signals on this car (Car-CAN via OBD pins 6/14)

**Every signal and how sure we are: [signal-status.md](signal-status.md). The evidence: [address-audit.md](address-audit.md).** The car
is a 2016 AZE0 with a 30 kWh battery, not a 2010 as first noted. The logger and the database use the
formulas below since that day; before it, battery current and climate power were wrong.

What the logger can read through the CAB-10087 cable, and what we **checked on this car**. "Confirmed" means
the value was compared against something real (a known state, another sensor, a test with a date).
Formulas use the byte numbering of the raw frame (byte 0 = first). Decoders: `firmware/leaf_can.h`,
`firmware/leaf_log.h`, `tools/leaflog.py`. Open database for everything else:
[dalathegreat/leaf_can_bus_messages](https://github.com/dalathegreat/leaf_can_bus_messages), file
`CAR-can_AZE0.dbc` (written for 2013+ cars; its layouts match this car's frames).

## Broadcast messages (listen only)

| ID | Signal | Formula | Status on this car |
|---|---|---|---|
| 0x385 | **Tyre pressures**, 4 tyres | bytes 2, 3, 4, 5 × 0.25 = psi; 0 = no reading yet (after power-on, until the wheels turn) | **Confirmed 17–18 Dec 2026**: a puncture took byte 3 from 37 psi (13 Dec) to 8 → 1.75 psi while the other three read 31–33; pumped up it read 24.75 |
| 0x385 | Tyre positions | **byte 3 = front left** (confirmed 18 Dec 2026: the car's own warning screen showed the front-left tyre while byte 3 was the low one). The database labels byte 3 "TirePressure2, FR?", so **its guess is wrong for this car**. Bytes 2, 4, 5: positions not confirmed | |
| 0x385 | TPMS warning flags | byte 0 went 0x0C → 0x1C and byte 1 0x00 → 0x04 when the low-pressure light came on | Seen 17 Dec 2026; exact bit meaning not decoded |
| 0x510 | **Climate power** (heater + air con, high-voltage side) | **(byte 3 >> 1) & 0x3F × 0.25 kW** | Confirmed 1 Jan 2027 against the VCM (22 11 51). Byte 3 & 0x7F × 0.25, used before, reads double. Full heat is about 3 kW; the battery supplies about 20 % more than this figure |
| 0x510 | **Energy counters** | motor: byte 0, 0.25 Wh per count, drive only; climate and other loads 0.02 Wh per count. They wrap, so add up the steps | Confirmed 2 Jan 2027: over 19 trips their sum is 1.003 x the battery's energy |
| 0x292 | **Forward acceleration** (and so road slope) | ((byte 0 << 4) \| (byte 1 >> 4)) x 0.01 - 20.28 = m/s²; minus the change of speed, / 9.81 = slope | Confirmed 2 Jan 2027: 0.95 against speed change; slope 0.92 against GPS climb |
| 0x355 | Speed shown on the dash | bytes 2-3 / 100 = km/h | Confirmed 2 Jan 2027: 1.12 x the real speed (80 shown = 71 real) |
| 0x5A9 | **Range on the dash and how the car works it out** | see [address-audit.md](address-audit.md) | Confirmed 2 Jan 2027: range = gids x 80 Wh x economy |
| 0x5C0 | Battery temperature | byte 2 >> 1, - 40 = °C; byte 0 >> 6: 1 warmest, 2 average, 3 coldest sensor | Confirmed 2 Jan 2027: same as LBC 21 04 |
| 0x509 | The car's clock | hours byte 1 >> 3, minutes byte 3 >> 2, seconds byte 2 >> 2 | Confirmed 2 Jan 2027: 1.6 s behind GPS |
| 0x54B | Climate status | byte 1 = 0x08 → climate off; other values = on (fan speed, vent mode also in this frame per DBC) | Confirmed 12–13 Dec 2026 (on/off times matched the driver's notes) |
| 0x54A | Climate set temperature | byte 4 x 0.5 = °C, 0 = climate off | Plausible, needs a parked test |
| 0x625 | **Lights** | byte 1, added up: 0x40 side, 0x20 dipped, 0x10 main beam, 0x08 fog | Confirmed 2 Jan 2027. Until then dipped (0x60) and main beam (0x50) were swapped here |
| 0x60D | Doors, locks, lights, indicators, key position | see [signal-status.md](signal-status.md) | Confirmed 2 Jan 2027, except which rear door is which side |
| 0x55B | Battery SOC (the car's own) | ((byte 0 << 2) \| (byte 1 >> 6)) / 10 = % | **Confirmed 1 Jan 2027**: same as the battery controller's SOC. The dash % is lower |
| 0x5BC | GIDs (energy left, 80 Wh each) | (byte 0 << 2) \| (byte 1 >> 6), **only when byte 5 bit 4 = 0** | **Confirmed 1 Jan 2027**: same as 0x5B3. When byte 5 bit 4 = 1 it is the size when new, always 375 |
| 0x5B3 | GIDs, state of health | ((byte 4 & 3) << 8) \| byte 5; byte 1 >> 1 = % | **Confirmed 1 Jan 2027**: health 59 % |
| 0x260 | Motor power | ((byte 2 << 4) \| (byte 3 >> 4)) × 0.05 − 100 = kW | **WRONG as power**: a dash gauge, 1.3 × real motor power in drive, 3.5 × in regen. Use 0x180 × 0x176 |
| 0x180 | **Motor torque** | bytes 2–3, top 12 bits, signed, × 0.305 = Nm | **Confirmed 1 Jan 2027** against the VCM (22 11 28). Torque × rpm × 2π / 60 = motor power in W |
| 0x176 | Motor speed | bytes 2–3 = rpm, 65535 = no value | **Confirmed 1 Jan 2027** against GPS speed |

## Dashboard during the puncture (18 Dec 2026)

Both master warning triangles on the upper display were lit (red and yellow). The lower display's warning
menu showed **1 warning only**: the low tyre, with a picture of the front-left tyre. So one low tyre can light
both master warnings on this car.

## Battery controller (LBC), asked through the gateway

Request `0x79B: 02 21 0G FF FF FF FF FF` (read-only service 0x21, group G), answer on `0x7BB` as ISO-TP
(the logger sends the flow control). Polling runs only while the car's CAN is active; any bus error stops it
and the logger goes back to listen-only for that power-on (happened once, 13 Dec 2026, at start-up).
Groups 1 (every 0.5 s), 2 and 4 (5 s), 3, 5, 6 (30 s).

Group 1 answer, byte numbering **including** the `61 01` at the start:

| Bytes | Meaning | Formula | Status |
|---|---|---|---|
| 2–5 | First current value (signed) | int32 big-endian / 1024 | **Don't use: reads 37 % too high** (the logger used it until 1 Jan 2027). × 0.730 gives amps |
| 8–11 | **Pack current** (signed) | int32 big-endian / 1024 = A, negative = discharge | **Confirmed 1 Jan 2027** against motor torque × speed and the charge used |
| 20–21 | Pack voltage | / 100 = V | Confirmed (348 V at ~37 %, 96 cells × ~3.62 V) |
| 22–23 | 12 V supply | / 1000 = V | Confirmed against the VCM (22 11 03) |
| 24–25 | Insulation sensor | raw | Same as 0x55B |
| 28–29 | "Hx" (LeafSpy) | / 100 | 27.64 |
| 31–33 | LBC SOC | / 10000 = % | 24.6 % on 12 Dec |
| 35–37 | **Capacity** | / 10000 = Ah | **47.10 Ah** (~17 kWh when full). New 30 kWh pack: about 80 Ah, so 59 % health, as the car itself reports |

Group 2 = 96 cell voltages (2 bytes each, mV). Group 4 = pack temperatures. Groups 3, 5, 6: other battery data.

## Not available on this cable

- **Seat heaters, radio:** nothing on Car-CAN (tested 13 Dec 2026, each switched on and off).
- **Separate heater and air-con power, fan voltage** (0x54F, 0x54C) and the **100 Hz battery broadcasts**
  (0x1DB current/voltage, 0x1DC) are on **EV-CAN** (OBD pins 12/13), which the CAB-10087 cable doesn't wire.
- Individual 12 V loads (lights, wipers, radio, demister): only as one total, from the LBC battery power minus
  motor and climate, while parked, or the VCM's own estimate (22 11 52, and 0x510 byte 4 >> 3 x 0.1 kW).

The rear window demister was listed here as not found. It is there: 0x35D, 0x625 byte 0 bit 0 and 0x50A.
