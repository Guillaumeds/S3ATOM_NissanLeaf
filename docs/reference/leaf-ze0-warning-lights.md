# Leaf ZE0 (2010–2013) dashboard lights

> **This car is a 2016 AZE0, not a ZE0.** This page was written when it was thought to be a 2010. Lights and tyre
> details may differ: check against the 2016 owner's manual before relying on them.

Own-words summary of the 2011 LEAF Owner's Manual (Nissan tech-info, revised edition) and the 2013 manual,
checked against Nissan's 2023/2025 European manual pages where the text is the same. Links in
[README.md](README.md). If a light isn't listed here, look in the manual's "Warning/indicator lights" chapter.

The ZE0 has two displays: the **upper display** (speed, clock, outside temperature, battery temperature,
eco indicator) right under the windscreen, and the **lower display** (power meter, battery charge, range,
dot-matrix message screen) behind the steering wheel.

## The two master warning lights (upper display)

| Light | Meaning | What to do |
|---|---|---|
| **Red triangle with "!"** (red master warning) | A **red** light on the lower display is on, or a red-level warning is on the message screen | Look at the lower display / message screen for the actual cause and act on it; red = stop safely as soon as possible |
| **Yellow/amber triangle with "!"** (yellow master warning) | A **yellow** light on the lower display is on, or a message is shown on the message screen | Look at the lower display / message screen; yellow = attention, not an emergency |

They never stand alone: they repeat a light or message below. Both can be on at once. On this car on
18 Dec 2026 a single low tyre lit **both** triangles; the warning menu on the lower display showed
"1 of 1" with a picture of the affected tyre (front left).

## Lower display lights that matter most

| Light | Meaning | What to do |
|---|---|---|
| **Low tyre pressure** (tyre section with "!") — steady | At least one tyre is well below the placard pressure | Stop, check all four tyres (pressures are also in our logger: [leaf-can-this-car.md](leaf-can-this-car.md)) |
| Low tyre pressure — **flashes ~1 min, then stays on** | TPMS fault (sensor/receiver), not low pressure | Dealer/tyre shop with a TPMS tool |
| **EV system warning** (car with "!") | Fault in motor/inverter, charger/charge port, Li-ion battery, cooling, shift control, or the emergency shut-off triggered. Normal: lights briefly when switching ON, then goes out | If it stays on: dealer diagnosis (read the codes). Known 2011–2013 bulletin: may stay on after using certain public charging posts |
| **Power limitation** ("turtle") | Motor power is reduced (very low battery, battery too hot/cold, or a fault) | Charge as soon as possible; drive gently |
| **Low battery charge** (battery symbol) | Li-ion charge is getting low | Recharge soon |
| **12-volt battery charge** (battery with + −) | On in ON (not READY) is normal; on in READY = the DC/DC converter isn't charging the 12 V battery | Dealer; the car will stop when the 12 V battery runs flat |
| Brake (red, "BRAKE"/"!" in circle) | Parking brake on, low brake fluid, or brake system fault | Release parking brake; if still on, stop and check |
| Airbag, ABS, VDC, seat belt, door open | Same as any Nissan | See manual |

## Tyres and TPMS

- Tyre size on the ZE0: **205/55 R16 91V** (read the tyre to be sure).
- Pressure: on the **placard on the driver's door pillar**. Third-party tables and later Leafs give
  **2.5 bar / 36 psi front and rear** (cold); not yet confirmed from this car's placard.
- The TPMS light goes off only after the tyre is re-inflated **and** the car is driven above about 25 km/h
  for a few minutes (sensors only report while the wheels turn).
- Cold weather lowers pressure (~0.1 bar per 10 °C), which can light the warning on a borderline tyre.
- The Leaf ZE0 normally has **no spare wheel**: a tyre repair kit (sealant + 12 V compressor) under the boot
  floor. Sealant only works for small tread punctures, not sidewalls or tyres driven flat.

Sources: 2011 LEAF Owner's Manual (revised), master warning light text; 2013 LEAF Owner's Manual, TPMS and EV
system warning light pages; 2011 Quick Reference Guide, power limitation and low charge lights; Nissan TSB NTB
09-101 (TPMS lamp steady = low pressure); Nissan Malta/Cyprus Leaf manual pages for 12 V charge and EV system
lights; Michelin / PureTyre pressure tables for 205/55 R16.
