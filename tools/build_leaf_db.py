#!/usr/bin/env python3
"""Build data/leaf/broadcast.json from the open CAN database (third_party/leaf_can_bus_messages) plus what was
seen and confirmed on this car (OVERLAY below). Re-run after editing OVERLAY or updating third_party:

    python3 tools/build_leaf_db.py
"""
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DBC_DIR = os.path.join(ROOT, 'third_party', 'leaf_can_bus_messages')
OUT = os.path.join(ROOT, 'data', 'leaf', 'broadcast.json')

# IDs the logger has seen on this car's Car-CAN (OBD 6/14), 11-13 Dec 2026, car in READY.
SEEN = [0x002, 0x02A, 0x174, 0x176, 0x180, 0x1CB, 0x1CC, 0x1D5, 0x1D6, 0x215, 0x216, 0x239, 0x245, 0x260, 0x280,
        0x284, 0x285, 0x286, 0x292, 0x2DE, 0x300, 0x351, 0x354, 0x355, 0x358, 0x35D, 0x385, 0x390, 0x421, 0x481,
        0x4F2, 0x509, 0x50A, 0x50D, 0x510, 0x54A, 0x54B, 0x551, 0x559, 0x55B, 0x56E, 0x576, 0x5A9, 0x5B3, 0x5BC,
        0x5C0, 0x5C5, 0x5E3, 0x5E4, 0x5E8, 0x5EB, 0x5F8, 0x5F9, 0x5FB, 0x5FC, 0x60D, 0x625, 0x6F6]

# Checked on this car (see docs/reference/leaf-can-this-car.md). 'warning' marks frames that carry warning or
# lamp state; tools/leafdiag.py reports every change in those.
OVERLAY = {
    0x385: {'name': 'TPMS', 'warning': True,
            'this_car': 'Tyre pressures bytes 2-5 x0.25 psi, 0 = no reading yet. Byte 3 = front left (car display, '
                        '18 Dec 2026). Warning flags: byte 0 0x0C->0x1C and byte 1 0x00->0x04 when the FL tyre went '
                        'low (17 Dec 2026).', 'status': 'confirmed'},
    0x510: {'this_car': '(byte 3 >> 1) & 0x3F x0.25 kW = climate power (heater + A/C), same as VCM 22 11 51',
            'status': 'confirmed'},
    0x54B: {'this_car': 'byte 1 == 0x08 -> climate off; confirmed 12-13 Dec 2026', 'status': 'confirmed'},
    0x625: {'warning': True,
            'this_car': 'byte 1: 0x00 off, 0x40 parking, 0x50 dipped, 0x60 full beam; confirmed 13 Dec 2026',
            'status': 'confirmed'},
    0x60D: {'warning': True, 'this_car': 'bytes 0/1 change with the lights (13 Dec 2026)', 'status': 'seen'},
    0x55B: {'this_car': 'SOC ((b0<<2)|(b1>>6))/10 %, same as LBC group 1', 'status': 'confirmed'},
    0x5BC: {'this_car': 'GIDs (b0<<2)|(b1>>6) when byte 5 bit 4 is 0; when it is 1 the size when new (375)', 'status': 'confirmed'},
    0x260: {'this_car': 'power gauge value, 1.3 x real motor power in drive and 3.5 x in regen; not for energy', 'status': 'checked'},
    0x50D: {'warning': True, 'status': 'unchecked', 'this_car': 'ready / charge / EV system warning lamps per DBC'},
    0x5C0: {'warning': True, 'status': 'unchecked', 'this_car': 'LB_Diagnosis_Trouble_Code in byte 7 per DBC'},
    0x5B3: {'warning': True, 'status': 'unchecked', 'this_car': 'health (byte 1 >> 1 = 59 %) and gids confirmed 1 Jan 2027; byte 0 is not a temperature'},
    0x5C5: {'warning': True, 'status': 'unchecked', 'this_car': 'odometer bytes 1-3 = km, confirmed 1 Jan 2027; parking brake per OVMS'},
    0x358: {'warning': True, 'status': 'unchecked', 'this_car': 'BCM: indicators, alarm per OBD manual / OVMS'},
    0x35D: {'warning': True, 'status': 'unchecked', 'this_car': 'BCM system control; rear defogger bits per OVMS (2013+)'},
    0x1CB: {'warning': True, 'status': 'unchecked', 'this_car': 'brake / regen status'},
}
# What the signals of the open database turned out to be on this car: every one was decoded from all recordings
# (11-31 Dec 2026) and compared with something independent. See docs/reference/address-audit.md.
# Signals not listed here are still "from the database only".
SIGNAL_CHECKS = {
    (0x5C5, 'ParkingBrakeStatus'): 'confirmed: on for 232,000 samples, never once while moving; the owner says it is foot-operated',
    (0x60D, 'BCM_PassengerDoorOpen'): 'fits the recordings: never on while moving; which door is which is from the open database, not tested by hand',
    (0x60D, 'BCM_DriverDoorOpen'): 'fits the recordings: never on while moving; which door is which is from the open database, not tested by hand',
    (0x60D, 'BCM_RearRightDoorOpen'): 'fits the recordings: never on while moving; which door is which is from the open database, not tested by hand',
    (0x60D, 'BCM_TrunkOpen'): 'fits the recordings: never on while moving; not tested by hand',
    (0x60D, 'BCM_RearLeftDoorOpen'): 'unclear: on in 8 % of samples while moving; needs a test by hand',
    (0x60D, 'BCM_LeftTurnSignalFeedback'): 'confirmed: the wheel then turns left',
    (0x60D, 'BCM_RightTurnSignalFeedback'): 'confirmed: the wheel then turns right',
    (0x358, 'TurnSignalStatus'): 'confirmed: 130 = left, 132 = right (the wheel then turns that way), 128 = off',
    (0x60D, 'BCM_HighBeamLights'): 'always 0 in the recordings',
    (0x60D, 'BCM_LeftTurnSignalCommand'): 'always 0 in the recordings, also while indicating',
    (0x60D, 'BCM_RightTurnSignalCommand'): 'always 0 in the recordings, also while indicating',
    (0x002, 'SteeringAngle'): 'WRONG AS LISTED: low byte first and signed (byte 1, byte 0) / 10 = degrees; read that way it spans -616..+610',
    (0x174, 'ShifterPosition'): 'confirmed against the VCM gear (22 11 56): AA park/neutral, BB drive, 99 reverse',
    (0x176, 'TmInputRevs_abs'): 'confirmed: motor rpm, constant ratio to GPS speed; 65535 = no value',
    (0x176, 'TmOutputRevs_abs'): 'confirmed: motor rpm / 8.19 (gear ratio of the 2013+ car); 65535 = no value',
    (0x180, 'MotorAmp'): 'confirmed as motor torque: x 0.305 = Nm (VCM 22 11 28), negative = regen',
    (0x1D5, 'AppliedRegenBraking_RegenTorque'): 'follows regen torque; the unit is not Nm (about 0.23 Nm per count)',
    (0x260, 'PowerConsumptMotor_m100_div0p05'): 'WRONG AS POWER: gauge value, 1.3 x the real motor power in drive, 3.5 x in regen',
    (0x280, 'VehicleSpeedCluster'): 'confirmed: the speed the dash shows, 2.8 % above GPS',
    (0x284, 'Wheel_Speed_FR'): 'plausible: agrees with the vehicle speed',
    (0x284, 'Wheel_Speed_FL'): 'plausible: agrees with the vehicle speed',
    (0x284, 'VehicleSpeedFromABS'): 'confirmed: km/h, 0.7 % below GPS. Best speed signal',
    (0x285, 'Wheel_Speed_RR'): 'plausible: agrees with the vehicle speed',
    (0x285, 'Wheel_Speed_RL'): 'plausible: agrees with the vehicle speed',
    (0x292, 'LeadAcidBatteryVoltage'): 'WRONG: stays near 12.8 while the 12 V system moves 11.9-14.4 V. Use LBC group 1 bytes 22-23 / 1000',
    (0x354, 'VehicleSpeedABS'): 'confirmed: / 100 = km/h, same as 0x284',
    (0x355, 'VehicleSpeedToVCM'): 'confirmed: the speed the dash shows, 2.8 % above GPS',
    (0x355, 'ClusterOdometerUnits'): 'confirmed: 0x40 = km',
    (0x421, 'DashShifterPosition'): 'confirmed against the VCM gear: 1 P, 2 R, 3 N, 4 D, 7 Eco',
    (0x510, 'ClimateControlPowerConsumption'): 'confirmed: x 0.25 = kW, same as VCM 22 11 51. The battery sees about 20 % more',
    (0x510, 'OutsideAmbientTemperature'): 'confirmed: / 2 - 40 = C, same as VCM 22 11 5D',
    (0x54A, 'AmbientTempAC'): 'confirmed: raw - 40 = C, within about 1 C of 0x510',
    (0x55B, 'LB_SOC'): 'confirmed: / 10 = %, same as LBC group 1; 1023 = no value',
    (0x55B, 'LB_IR_Sensor_Wave_Voltage'): 'confirmed: insulation sensor, same as LBC group 1 bytes 24-25',
    (0x5A9, 'RangeInstrument'): 'plausible: / 10 = km on the dash (OVMS formula), follows the dash %; 8191 = no value',
    (0x5B3, 'BatteryPackTemperature'): 'NOT A TEMPERATURE: only the steps 80, 100 and 120 (pack at 6-14, 13-23 and 24 C), a gauge level',
    (0x5B3, 'BatteryStateOfHealth'): 'confirmed: 59 %, same as 0x5BC and as 46.9 Ah against a new 30 kWh pack (71 % against 24 kWh); model not settled',
    (0x5B3, 'BatteryGIDS'): 'confirmed: same as the current gids in 0x5BC, without the 375 mix-up; 1023 = no value. Use this one',
    (0x5BC, 'LB_Remain_Capacity'): 'confirmed only when byte 5 bit 4 is 0; otherwise it is the size when new (375)',
    (0x5BC, 'LB_New_Full_Capacity'): 'WRONG on this car: gives 330-1450 Wh (24 kWh layout)',
    (0x5BC, 'LB_Average_Battery_Temperature'): 'WRONG on this car: gives 40-80 C with the pack at 6-24 C; a gauge level, see 0x5B3',
    (0x5BC, 'LB_Capacity_Deterioration_Rate'): 'confirmed: state of health as the controller reports it, 59 %',
    (0x5BC, 'LB_Remaining_Capaci_Segment_Swit'): 'WRONG BIT on this car: the switch between now and when new is byte 5 bit 4',
    (0x5C5, 'Odometer'): 'confirmed: km (0.967 km of wheel speed per step)',
    (0x5F9, 'SystemTimeHours'): 'NOT USABLE: differs from UTC by another amount on other days',
    (0x5F9, 'SystemTimeMinutes'): 'NOT USABLE: differs from UTC by another amount on other days',
}
# Values that mean nothing on this car: kept in broadcast.json, not turned into readings by tools/leafdb.py.
WRONG_SIGNALS = {(0x002, 'SteeringAngle'), (0x292, 'LeadAcidBatteryVoltage'), (0x5B3, 'BatteryPackTemperature'),
                 (0x5BC, 'LB_Remain_Capacity'), (0x5BC, 'LB_New_Full_Capacity'),
                 (0x5BC, 'LB_Average_Battery_Temperature')}
WARN_WORDS = re.compile(r'warn|lamp|light|fail|error|fault|dtc|malf|alarm|tpms|tire|tyre|turtle|limit', re.I)


def parse_dbc(path, bus):
    msgs = {}
    cur = None
    text = open(path, encoding='latin-1').read()
    for line in text.splitlines():
        m = re.match(r'BO_ (\d+) (\S+?):\s*(\d+)\s+(\S+)', line)
        if m:
            fid = int(m.group(1))
            cur = msgs.setdefault(fid, {'id': '0x%03X' % fid, 'name': m.group(2), 'dlc': int(m.group(3)),
                                        'sender': m.group(4), 'bus': bus, 'signals': []})
            continue
        m = re.match(r'\s+SG_ (\S+)\s*(M|m\d+)?\s*:\s*(\d+)\|(\d+)@(\d)([+-]) \(([^,]+),([^)]+)\) \[[^]]*\] "([^"]*)"',
                     line)
        if m and cur is not None:
            cur['signals'].append({'name': m.group(1), 'mux': m.group(2) or None, 'start': int(m.group(3)),
                                   'len': int(m.group(4)), 'byte_order': 'intel' if m.group(5) == '1' else 'motorola',
                                   'signed': m.group(6) == '-', 'scale': float(m.group(7)),
                                   'offset': float(m.group(8)), 'unit': m.group(9)})
    for m in re.finditer(r'CM_ SG_ (\d+) (\S+) "((?:[^"\\]|\\.)*)";', text, re.S):
        fid = int(m.group(1))
        for s in msgs.get(fid, {}).get('signals', []):
            if s['name'] == m.group(2):
                s['comment'] = ' '.join(m.group(3).split())
    for m in re.finditer(r'CM_ BO_ (\d+) "((?:[^"\\]|\\.)*)";', text, re.S):
        fid = int(m.group(1))
        if fid in msgs and m.group(2).strip():
            msgs[fid]['comment'] = ' '.join(m.group(2).split())
    return msgs


def main():
    used = set()
    car = parse_dbc(os.path.join(DBC_DIR, 'CAR-can_AZE0.dbc'), 'Car-CAN (AZE0 database)')
    ev = parse_dbc(os.path.join(DBC_DIR, 'EV-can_ZE0.dbc'), 'EV-CAN (ZE0 database)')
    out = []
    for fid in sorted(set(car) | set(SEEN) | set(OVERLAY)):
        e = dict(car.get(fid) or ev.get(fid) or {'id': '0x%03X' % fid, 'name': None, 'signals': [],
                                                  'bus': 'not in database'})
        if fid not in car and fid in ev:
            e['bus'] = 'EV-CAN (ZE0 database), also seen on Car-CAN' if fid in SEEN else e['bus']
        e['seen_on_this_car'] = fid in SEEN
        ov = OVERLAY.get(fid, {})
        e['warning'] = bool(ov.get('warning')) or any(WARN_WORDS.search(s['name'] + ' ' + s.get('comment', ''))
                                                      for s in e['signals'])
        if ov.get('name') and not e.get('name'):
            e['name'] = ov['name']
        for s in e['signals']:
            if (fid, s['name']) in SIGNAL_CHECKS:
                s['check'] = SIGNAL_CHECKS[(fid, s['name'])]
                used.add((fid, s['name']))
            if (fid, s['name']) in WRONG_SIGNALS:
                s['wrong'] = True
        if 'this_car' in ov:
            e['this_car'] = ov['this_car']
        e['status'] = ov.get('status', 'database only' if fid not in SEEN else 'seen, not decoded')
        e['source'] = 'third_party/leaf_can_bus_messages' + (' + this car' if fid in SEEN else '')
        out.append(e)
    assert used == set(SIGNAL_CHECKS), f'no such signal: {set(SIGNAL_CHECKS) - used}'
    evonly = [dict(v, seen_on_this_car=False, status='EV-CAN only (not on our cable)',
                   source='third_party/leaf_can_bus_messages/EV-can_ZE0.dbc',
                   warning=any(WARN_WORDS.search(s['name'] + ' ' + s.get('comment', '')) for s in v['signals']))
              for k, v in sorted(ev.items()) if k not in car and k not in SEEN]
    data = {'_about': 'Broadcast CAN frames: Car-CAN (OBD 6/14, what the logger reads) from CAR-can_AZE0.dbc merged '
                      'with what was seen/confirmed on this car, then EV-CAN-only frames for reference. '
                      'Generated by tools/build_leaf_db.py; edit OVERLAY there, not this file.',
            'car_can': out, 'ev_can_only': evonly}
    with open(OUT, 'w') as f:
        json.dump(data, f, indent=1)
    print(f'car_can {len(out)} frames ({sum(e["seen_on_this_car"] for e in out)} seen on this car, '
          f'{sum(e["warning"] for e in out)} flagged warning), ev_can_only {len(evonly)}')


if __name__ == '__main__':
    main()
