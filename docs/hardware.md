# Hardware

## Parts on hand (Mouser orders Oct/Nov 2026)

| Part | Mouser | Role here |
|---|---|---|
| M5Stack **CoreS3 SE** ("CS3") | 170-K128-SE | Controller: ESP32-S3, 16 MB flash, 8 MB quad PSRAM, microSD, RTC, 2" touch screen. **No battery, no base: only Port A** |
| **Unit GPS SMA** (AT6668, ATGM336H module) + 1 m active antenna | 170-U190 | GPS, UART 115200 8N1, NMEA 0183 4.1, up to 10 Hz, 5 V / 41 mA |
| **Unit CAN**, isolated (CA-IS3050G) | 170-U085 | CAN transceiver, 5 V from Grove only, CAN_H/CAN_L on an HT3.96-4P plug; loose 120 Ω resistor (leave it off: the car's bus is already terminated) |
| SparkFun **OBD-II to DB9** cable | 474-CAB-10087 | Wires OBD 2, 4, 5, 6, 7, 10, 14, 15, 16; **not 12/13**. CAN = Car-CAN only: OBD 6 → DB9 3 (CAN-H), 14 → 5 (CAN-L), 5 → 1 (signal GND), 16 → 9 (+12 V, leave empty). Battery data is polled through the gateway (0x79B → 0x7BB, as LeafSpy does); the 100 Hz EV-CAN broadcasts are not reachable with it |
| AtomS3 Lite ×3 | 170-C124 | One in the biltong box; two spare (possible Car-CAN node later) |
| Grove hub (U006), Atom Port ABC base (A130) | 170-U006, 170-A130 | In the biltong box. The A130 fits the Atom only, not the CS3 |

## Wiring as built (no base)

| Unit wire | Goes to | CS3 signal |
|---|---|---|
| CAN unit, all 4 | **Port A** (Grove plug) | yellow = G2 = CAN TX, white = G1 = CAN RX |
| GPS red / black | Spliced onto the CAN unit's Grove cable red / black | 5 V / GND (Port A's 5 V = header pin 28 = `BUS_OUT`, same rail) |
| GPS yellow + white | The **two holes of the middle column** of the 2 × 15 M5-Bus header (8th from either end): pins 15 (G18) and 16 (G17) | Either way round: the firmware listens on both pins first, takes the one carrying NMEA as RX and only then drives the other as TX |
| OBD cable (CAB-10087, DB9 end cut off) | CAN unit screw terminal: **orange → H, green → L, brown → G** | See the cable table below |


### OBD cable as found (11 Dec 2026, continuity-tested)

![Leaf socket vs cable plug, with the measured colours](leaf-obd-colours.png)

Leaf pin use from the [Nissan Leaf OBD-II manual, diagnostic connector](https://leaf-obd.readthedocs.io/en/latest/diagnostic-connector.html) (mating-end view): Car-CAN H 6 / L 14, EV-CAN H 13 / L 12, AV-CAN H 11 / L 3, chassis GND 4, signal GND 5, +12 V when on 8, permanent +12 V 16.

The cut CAB-10087 has **8 wires** and its colours do **not** follow SparkFun's drawing (that shows 9 wires, red = pin 6).
Found with the firmware's wire tester (header holes 22/24/26 with pull-ups, probe = GND from hole 1):

| Wire | OBD pin | Use |
|---|---|---|
| orange | 6 CAN-H | CAN unit **H** |
| green | 14 CAN-L | CAN unit **L** |
| brown | 4 chassis GND | CAN unit **G** (no wire reaches pin 5, signal GND) |
| **red** | **16 +12 V battery, always live** | taped, never connected |
| yellow | 7 K-line | taped |
| white | 15 L-line | taped |
| blue | 10 J1850− | taped |
| pink | 2 J1850+ | taped |

OBD plug face (pins towards you): row 1–8 on top with **1 at the top right**, 16 bottom left (mirror of the car socket).
The 120 Ω resistor that came with the CAN unit is not fitted (the car's bus is already terminated).

Why the middle column: pin n sits in column (n+1)/2, so pins 15 and 16 are column 8 of 15, the same from either
end. Turning the board round only swaps 15 and 16.

Which hole is which: seen from the bottom with the Port A / USB-C side at the bottom edge (header across the top),
**pin 1 is the right-hand end of the outer row**. Odd pins run along the outer row (nearer the edge), even pins
along the inner row. So pin 15 (G18, GPS white) = outer row, middle; pin 16 (G17, GPS yellow) = inner row, middle.
Sources: M5Stack's photo of an opened CoreS3 with the pin-label sticker (header left, Port A right, GND ×3 at the
top of the outer row), and the docs pinmap (bottom view, pin 1 top) matched to the K128-SE bottom product photo.
Both agree. The firmware still listens on both pins before driving either, in case of a swap.

## CS3 ports (for reference)

| Port | Where | Pins (yellow / white) | Use |
|---|---|---|---|
| A (red) | CS3 body | G2 / G1 (I2C SDA / SCL by default; any function can be routed there) | CAN unit |
| B (black) | **DIN Base or M5GO Bottom3 only** | G9 / G8 | Not used |
| C (blue) | **DIN Base or M5GO Bottom3 only** | G17 / G18 | Same pins as the header's middle column (GPS) |

GPS and CAN can't share one port, by WAGO or by Grove hub: each module drives its own signal wire, and two
outputs on one ESP32 pin corrupt both. Only 5 V and GND could be shared. A hub only works for I2C units.

## Grove 5 V on the CS3 (schematic sheet 6)

- **`BUS_OUT_EN` = 0 (AW9523 at I2C 0x58, internal bus G12/G11):** the Grove 5 V rail (`BUS_OUT`) is joined
  to the USB/PMU 5 V rail through U19. On USB, the Grove ports get 5 V (680 mA max). The DIN Base feeds the
  CS3 the same way, from 12 V. Works with either power source; the firmware will set it explicitly
  (the AW9523 power-on state is not confirmed).
- **`BUS_OUT_EN` = 1:** the Grove ports are fed instead from the SY7088 boost converter (U14, `BOOST_EN`),
  which runs off the AXP2101 system rail (live on USB power too), and the Grove rail no longer feeds the CS3.
  This is what M5Unified's `setExtOutput(true)` does. Fine on USB power; wrong with a DIN Base, which powers
  the CS3 *through* the Grove/M5-Bus 5 V rail.
- **`USB_OTG_EN` = 1:** feeds 5 V out of the USB-C port (USB host mode) and disconnects USB power in. Keep it 0.

## Base needed for the car

**M5Stack Base DIN (M132):** 9–24 V DC input (5.5 × 2.1 mm barrel, centre positive) with an SY8303 buck,
500 mAh battery, power switch, Port B and Port C. Takes 12 V from OBD pin 16 (permanent) or pin 8 (ignition).
The M5GO Bottom3 also adds Ports B/C but has no 12 V input.

## Datasheets and schematics

- CS3 SE: [docs page](https://docs.m5stack.com/en/core/CoreS3-SE), [schematic](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/498/Sch_M5_CoreS3_SE_v1.0.pdf)
- Unit CAN (U085): [docs page](https://docs.m5stack.com/en/unit/can), [schematic](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/586/SCH_UNIT_ISOCAN_v1.1.pdf), [CA-IS3050G](https://m5stack.oss-cn-shenzhen.aliyuncs.com/resource/docs/datasheet/unit/CA-IS3050G.pdf)
- Unit GPS SMA (U190): [docs page](https://docs.m5stack.com/en/products/sku/U190), [CASIC protocol (AT6668 configuration commands)](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1173/CASIC_Multi-mode_Satellite_Navigation_Receiver_Protocol_Specification.pdf)
- Base DIN (M132): [docs page](https://docs.m5stack.com/en/base/DIN%20BASE), [schematic](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/559/SCH_DinBase_V1.1.pdf)
- Leaf OBD pinout: [leaf-obd](https://leaf-obd.readthedocs.io/en/latest/diagnostic-connector.html); CAN messages: [dalathegreat/leaf_can_bus_messages](https://github.com/dalathegreat/leaf_can_bus_messages)
