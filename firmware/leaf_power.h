// CoreS3 SE power-up: screen backlight and LCD reset, and switch on the 5 V that feeds the Grove port (Port A: CAN unit, and the GPS spliced
// onto its cable) and the M5-Bus 5V pin. Nothing does this unless software does: M5Stack's own libraries
// do it at startup, ESPHome doesn't, so without this the CAN and GPS units get no power.
//
// The sequence and register values are copied from M5Stack's code:
//   M5GFX  src/board_detect/m5/pmic_ops.hpp      cores3_vbus_5v_power_on
//   M5GFX  src/board_detect/m5/esp32s3_cores3.inl precharge_bus_out
//   M5Unified src/utility/Power_Class.inl        _core_s3_bus_precharge / _core_s3_output_locked
// Internal I2C (G12 SDA / G11 SCL), 100 kHz: AW9523B IO expander 0x58, AXP2101 PMIC 0x34.
//   AW9523 P0_1 = BUS_OUT_EN (5 V onto the Grove/M-Bus rail), P1_7 = BOOST_EN (SY7088 5 V boost).
// BUS_OUT_EN is switched on after short pulses that precharge the rail: switching it straight onto an
// empty rail can pull the PMIC's supply under its threshold on a weak USB port and power the board off.
#pragma once
#include "esphome/components/i2c/i2c_bus.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace leaf_power {

static const char *const TAG = "power";
static const uint8_t AW = 0x58, AXP = 0x34;
static const char *grove_status = "not started";

static bool wr_(esphome::i2c::I2CBus *bus, uint8_t addr, uint8_t reg, uint8_t val) {
  uint8_t b[2] = {reg, val};
  return bus->write_readv(addr, b, 2, nullptr, 0) == esphome::i2c::ERROR_OK;
}
static bool rd_(esphome::i2c::I2CBus *bus, uint8_t addr, uint8_t reg, uint8_t *val) {
  return bus->write_readv(addr, &reg, 1, val, 1) == esphome::i2c::ERROR_OK;
}
static bool bits_(esphome::i2c::I2CBus *bus, uint8_t addr, uint8_t reg, uint8_t mask, bool on) {
  uint8_t v;
  if (!rd_(bus, addr, reg, &v)) return false;
  return wr_(bus, addr, reg, on ? (v | mask) : (v & ~mask));
}

// Returns nullptr on success, else the step that failed.
static const char *power_up_(esphome::i2c::I2CBus *bus) {
  // cores3_vbus_5v_power_on, in order (device 1 = AXP2101, device 0 = AW9523)
  if (!bits_(bus, AXP, 0x23, 0x1F, false)) return "AXP2101 not answering (reg 0x23)";  // no power-off on DCDC dips
  if (!bits_(bus, AW, 0x02, 0x05, true)) return "AW9523 not answering (reg 0x02)";
  if (!bits_(bus, AW, 0x03, 0x83, true)) return "AW9523 reg 0x03";  // P1_7 BOOST_EN, P1_0/P1_1 (LCD reset high)
  if (!wr_(bus, AW, 0x04, 0x18)) return "AW9523 reg 0x04";          // P0 direction: P0_3/P0_4 inputs
  if (!wr_(bus, AW, 0x05, 0x0C)) return "AW9523 reg 0x05";          // P1 direction: P1_2/P1_3 inputs
  if (!wr_(bus, AW, 0x11, 0x10)) return "AW9523 reg 0x11";          // P0 push-pull
  if (!wr_(bus, AW, 0x12, 0xFF)) return "AW9523 reg 0x12";          // P0 GPIO mode
  if (!wr_(bus, AW, 0x13, 0xFF)) return "AW9523 reg 0x13";          // P1 GPIO mode
  if (!wr_(bus, AXP, 0x99, 26)) return "AXP2101 reg 0x99";          // DLDO1 (backlight) 3.1 V (M5GFX setBrightness)
  if (!wr_(bus, AXP, 0x90, 0xBF)) return "AXP2101 reg 0x90";        // LDOs on, DLDO1 (backlight) included
  if (!wr_(bus, AXP, 0x94, 28)) return "AXP2101 reg 0x94";          // ALDO3 3.3 V
  if (!wr_(bus, AXP, 0x95, 28)) return "AXP2101 reg 0x95";          // ALDO4 3.3 V (SD card)
  // LCD reset pulse on AW9523 P1_1 (M5GFX rst_control), before the display driver starts
  if (!bits_(bus, AW, 0x03, 0x02, false)) return "AW9523 LCD reset low";
  esphome::delay(20);
  if (!bits_(bus, AW, 0x03, 0x02, true)) return "AW9523 LCD reset high";
  esphome::delay(120);
  return nullptr;
}

// Returns nullptr on success, else the step that failed. Needs power_up_() first (AW9523 set up).
static const char *bus_out_on_(esphome::i2c::I2CBus *bus) {
  // precharge_bus_out
  const uint8_t BUS_EN = 0x02;
  uint8_t p0;
  if (!rd_(bus, AW, 0x02, &p0)) return "AW9523 read 0x02";
  if (p0 & BUS_EN) return nullptr;  // already on
  const uint8_t off = p0;
  auto confirm_off = [&]() -> int {  // 0 off, 1 on, -1 unknown
    bool read_ok = false;
    uint8_t cur = 0;
    for (int r = 0; r < 3; r++) {
      wr_(bus, AW, 0x02, off);
      read_ok = rd_(bus, AW, 0x02, &cur);
      if (read_ok && !(cur & BUS_EN)) return 0;
    }
    return read_ok ? 1 : -1;
  };
  for (uint32_t i = 0; i < 8; i++) {
    if (!wr_(bus, AW, 0x02, off | BUS_EN)) {
      int st = confirm_off();
      if (st == 1) break;
      return st == 0 ? "precharge write failed" : "precharge read failed";
    }
    esphome::delayMicroseconds(i * 16);
    if (!wr_(bus, AW, 0x02, off)) {
      int st = confirm_off();
      if (st == -1) return "precharge read failed";
      if (st == 1) break;
    }
    esphome::delayMicroseconds(1000);
  }
  for (int r = 0; r < 3; r++) {
    uint8_t cur = 0;
    if (wr_(bus, AW, 0x02, off | BUS_EN) && rd_(bus, AW, 0x02, &cur) && cur == (off | BUS_EN)) return nullptr;
  }
  return "final BUS_OUT_EN write failed";
}

static bool base_ok = false;

// At boot, before the display starts: backlight, LCD reset, AW9523 set-up, BOOST_EN.
static void power_up_base(esphome::i2c::I2CBus *bus) {
  const char *err = power_up_(bus);
  base_ok = err == nullptr;
  grove_status = base_ok ? "off (switching on 10 s after boot)" : err;
  if (!base_ok) ESP_LOGE(TAG, "Power set-up failed: %s", err);
}

// 10 s after boot: BUS_OUT_EN with precharge.
static void enable_grove_5v(esphome::i2c::I2CBus *bus) {
  if (!base_ok) return;
  grove_status = "switching on";
  const char *err = bus_out_on_(bus);
  if (err == nullptr) {
    grove_status = "on";
    ESP_LOGW(TAG, "Grove / M-Bus 5V switched on");
  } else {
    grove_status = err;
    ESP_LOGE(TAG, "Grove 5V not switched on: %s", err);
  }
}

}  // namespace leaf_power
