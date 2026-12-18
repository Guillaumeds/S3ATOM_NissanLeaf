# CAN signals on this car (2010 Leaf ZE0, Car-CAN via OBD pins 6/14)

What the logger can read through the CAB-10087 cable, and what we **checked on this car**. "Confirmed" means
the value was compared against something real (a known state, another sensor, a test with a date).
Formulas use the byte numbering of the raw frame (byte 0 = first). Decoders: `firmware/leaf_can.h`,
`firmware/leaf_log.h`, `tools/leaflog.py`. Open database for everything else:
[dalathegreat/leaf_can_bus_messages](https://github.com/dalathegreat/leaf_can_bus_messages), file
`CAR-can_AZE0.dbc` (written for 2013+ cars; most Car-CAN messages are the same on the ZE0).

## Broadcast messages (listen only)

| ID | Signal | Formula | Status on this car |
|---|---|---|---|
| 0x385 | **Tyre pressures**, 4 tyres | bytes 2, 3, 4, 5 × 0.25 = psi; 0 = no reading yet (after power-on, until the wheels turn) | **Confirmed 17–18 Dec 2026**: a puncture took byte 3 from 37 psi (13 Dec) to 8 → 1.75 psi while the other three read 31–33; pumped up it read 24.75 |
| 0x385 | Tyre positions | **byte 3 = front left** (confirmed 18 Dec 2026: the car's own warning screen showed the front-left tyre while byte 3 was the low one). The database labels byte 3 "TirePressure2, FR?", so **its guess is wrong for this car**. Bytes 2, 4, 5: positions not confirmed | |
| 0x385 | TPMS warning flags | byte 0 went 0x0C → 0x1C and byte 1 0x00 → 0x04 when the low-pressure light came on | Seen 17 Dec 2026; exact bit meaning not decoded |
| 0x510 | **Climate power** (heater + air con, high-voltage side) | byte 3 & 0x7F × 0.25 kW | **Confirmed 12 Dec 2026**: heater on full read 18–22 (4.5–5.5 kW) while the battery controller measured 4.6–5.1 kW for the whole car, parked. 13 Dec: full heat 6 kW, air con without heat 0.5 kW, fan only 0 kW. The database agrees (0.25 kW/bit) |
| 0x510 | Aux / motor energy counters | per DBC (`IntegratedPowerConsumptionAux`, `...Motor`) | Not yet used |
| 0x54B | Climate status | byte 1 = 0x08 → climate off; other values = on (fan speed, vent mode also in this frame per DBC) | Confirmed 12–13 Dec 2026 (on/off times matched the driver's notes) |
| 0x54A | Climate set temperature etc. | see DBC | Not decoded |
| 0x625 | **Lights** | byte 1: 0x00 off, 0x40 parking, 0x50 dipped, 0x60 full beam | **Confirmed 13 Dec 2026** (light switch cycled every ~2 s) |
| 0x60D | Body control: lights, indicators | byte 0/1 bits change with the lights | Changes seen with the light test; per-bit meaning per DBC (`BCM_*`), not checked |
| 0x55B | Battery SOC (the car's own) | ((byte 0 << 2) \| (byte 1 >> 6)) / 10 = % | Plausible (37.6 % when the dash showed 23 %; the dash % is lower) |
| 0x5BC | GIDs (energy left, ~77.5 Wh each) | (byte 0 << 2) \| (byte 1 >> 6) | Gave 50 and 44 at 23 % and 20 % on the dash, but once 375: the ZE0 frame appears multiplexed, so treat with care |
| 0x260 | Motor power | ((byte 2 << 4) \| (byte 3 >> 4)) × 0.05 − 100 = kW | Shape right, but reads ~10–30 % below the battery's own power in drive and badly in regen; use the LBC current instead |
| 0x176 | Motor speed | bytes 2–3 = rpm | Plausible |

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
| 2–5 | Pack current (signed) | int32 big-endian / 1024 = A, negative = discharge | **Confirmed 12 Dec 2026**: × voltage matched the heater's 0x510 power, parked |
| 8–11 | Second current value | int32 / 1024 | ~25 % lower than bytes 2–5; not used |
| 20–21 | Pack voltage | / 100 = V | Confirmed (348 V at ~37 %, 96 cells × ~3.62 V) |
| 28–29 | "Hx" (LeafSpy) | / 100 | 27.64 |
| 31–33 | LBC SOC | / 10000 = % | 24.6 % on 12 Dec |
| 35–37 | **Capacity** | / 10000 = Ah | **47.10 Ah** (new: 66.2 Ah) → ~71 % health, ~17 kWh when full |

Group 2 = 96 cell voltages (2 bytes each, mV). Group 4 = pack temperatures. Groups 3, 5, 6: other battery data.

## Not available on this cable

- **Seat heaters, radio:** nothing on Car-CAN (tested 13 Dec 2026, each switched on and off).
- **Rear window demister:** no signal found (13 Dec 2026). The database puts it in 0x50A / 0x54C, but nothing
  changed when it was switched; what we first took for it was the full-beam signal.
- **Separate heater and air-con power, fan voltage** (0x54F, 0x54C) and the **100 Hz battery broadcasts**
  (0x1DB current/voltage, 0x1DC) are on **EV-CAN** (OBD pins 12/13), which the CAB-10087 cable doesn't wire.
- Individual 12 V loads (lights, wipers, radio, demister): only as one total, from the LBC battery power minus
  motor and climate, while parked.
