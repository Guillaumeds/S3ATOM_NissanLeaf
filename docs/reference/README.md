# Reference library (car + logger)

Start here when troubleshooting. Everything is either written in our own words or linked: the repo is public,
so Nissan's manuals are **not** committed. Run `tools/fetch_manuals.sh` to download the PDFs into
`docs/reference/pdf/` (git-ignored) on any machine with normal internet access.

| File | What's in it |
|---|---|
| [leaf-ze0-warning-lights.md](leaf-ze0-warning-lights.md) | Dashboard lights on the 2010–2013 Leaf (ZE0): upper and lower display, what each means, what to do; tyre pressures and TPMS |
| [leaf-can-this-car.md](leaf-can-this-car.md) | CAN signals confirmed on **this** car (with dates and how they were checked), and what is not on the cable we use |
| [address-audit.md](address-audit.md) | **Every address checked against the recordings (1 Jan 2027)**: what is wrong, what is confirmed, and why the car is a 2016 30 kWh AZE0 |
| [community-addresses.md](community-addresses.md) | Addresses others have published for the 2013-2017 Leaf, and whether they hold on this car; what is worth adding to the logger |
| [range-formula.md](range-formula.md) | The distance-left formula: how it works, how far off it is, what was tried (2 Jan 2027) |
| [slope-speed.md](slope-speed.md) | Battery use at each speed and slope, and the best speed for a whole trip, from the recorded drives (2 Jan 2027) |
| [leaf-database.md](leaf-database.md) | The readings database (D1): every table, column and reading key with its meaning (generated) |
| [leaf-diag-polling.md](leaf-diag-polling.md) | What the logger asks each control unit for, how often, the read-only whitelist, and what could be cut |
| [logger-hardware.md](logger-hardware.md) | The logger: CoreS3 SE, Unit CAN, Unit GPS, OBD cable, how the firmware uses them, where the datasheets are |
| [../../data/leaf/README.md](../../data/leaf/README.md) | **Diagnostic database**: control units and their CAN IDs, every broadcast frame, fault codes; `tools/leafdiag.py` reads a log and reports warnings, tyre pressures and fault codes |
| [../../third_party/](../../third_party/) | Open-source Leaf projects copied under their licences (CAN database, OVMS Leaf code, Leaf OBD manual) |
| [../hardware.md](../hardware.md) | Wiring as built (pins, cable colours measured on 11 Dec 2026) |
| [../SETUP.md](../SETUP.md) | First install and Wi-Fi updates |

## Official manuals (links)

The car is a **2016** Leaf (AZE0, 30 kWh, UK-built; [address-audit.md](address-audit.md)), so the 2016 manual is the
closest. Notes here about the 2010-2013 ZE0 were written when the car was thought to be a 2010.
Nissan Europe's owner portal only serves the 2017+
(ZE1) manual as a PDF; for the ZE0 the North-American 2011–2013 manuals are the closest official text. The
European car differs in units (km, bar), charge-port/charging-cable details and some equipment, but the
warning lights, TPMS and EV system behave the same.

| Document | Link |
|---|---|
| 2011 LEAF Owner's Manual (revised), Nissan tech-info | https://www.nissan-techinfo.com/refgh0v/og/leaf/2011-nissan-leaf.pdf |
| Nissan tech-info index of all LEAF owner's manuals (2011+, incl. French editions) | https://www.nissan-techinfo.com/deptog.aspx?dept_id=148 |
| 2011 LEAF Owner's Manual (mirror) | https://www.ltrr.arizona.edu/~katie/kt/misc/Leaf/Manuals/2011-leaf-owner-manual.pdf |
| 2011 LEAF Quick Reference Guide (mirror) | https://www.ltrr.arizona.edu/~katie/kt/misc/Leaf/Manuals/2011-leaf-quick-reference-guide.pdf |
| 2011 LEAF Navigation System Manual (mirror) | https://www.ltrr.arizona.edu/~katie/kt/misc/Leaf/Manuals/2011-leaf-navigation-manual.pdf |
| 2012 LEAF Owner's Manual (mirror) | http://large.stanford.edu/courses/2012/ph240/landreman1/docs/2012-Nissan-LEAF.pdf |
| 2013 LEAF Owner's Manual, Nissan USA (AZE0, very close for lights/TPMS) | https://owners.nissanusa.com/content/techpub/ManualsAndGuides/LEAF/2013/2013-LEAF-owner-manual.pdf |
| Leaf (ZE1, 2017+) Owner's Manual, Nissan Ireland (for comparison only) | https://libs-europe.nissan-cdn.net/nissan-prod-iom/ie/en/leaf-om_ze1_en7_2017-present/pdf/leaf-om_ze1_en7_november-2022.pdf |

**Service manual (ESM / workshop manual):** Nissan sells the electronic service manual to the trade (and
in the US through its tech-info subscription). No official free copy exists; don't use pirated copies.
Nissan technical service bulletins for 2011–2013 Leafs are public on NHTSA (search "LEAF" at
https://www.nhtsa.gov/recalls, e.g. NTB 09-101 TPMS, and the "EV warning light on after a PEP charging
station" bulletin).

## Community references

- Leaf OBD-II pinout and CAN background: https://leaf-obd.readthedocs.io/en/latest/diagnostic-connector.html
- CAN message database (DBC files, GPL-3.0): https://github.com/dalathegreat/leaf_can_bus_messages
  (`CAR-can_AZE0.dbc` for the Car-CAN we read, `EV-can_ZE0.dbc` for the EV-CAN we can't reach)
- Forum: https://mynissanleaf.com (e.g. "Two Master warning Lights", "EV system warning light 2011 LEAF")
