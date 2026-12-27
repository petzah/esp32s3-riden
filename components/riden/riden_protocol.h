// Pure (ESPHome-independent) Modbus RTU and Riden RD60xx helpers.
// Kept free of framework dependencies so it can be unit-tested on the host.
#pragma once

#include <cstring>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace esphome {
namespace riden {

// ---------------------------------------------------------------------------
// Riden RD60xx holding register map (Modbus function 0x03 / 0x06 / 0x10)
// ---------------------------------------------------------------------------
namespace reg {
static const uint16_t MODEL_ID = 0;
static const uint16_t SERIAL_HI = 1;
static const uint16_t SERIAL_LO = 2;
static const uint16_t FIRMWARE = 3;
static const uint16_t TEMP_INT_SIGN = 4;
static const uint16_t TEMP_INT_VALUE = 5;
// 6, 7: internal temperature in Fahrenheit (unused)
static const uint16_t V_SET = 8;
static const uint16_t I_SET = 9;
static const uint16_t V_OUT = 10;
static const uint16_t I_OUT = 11;
static const uint16_t P_OUT_HI = 12;
static const uint16_t P_OUT_LO = 13;
static const uint16_t V_IN = 14;
static const uint16_t KEYPAD_LOCK = 15;
static const uint16_t PROTECTION = 16;  // 0 = none, 1 = OVP, 2 = OCP
static const uint16_t CV_CC = 17;       // 0 = CV, 1 = CC
static const uint16_t OUTPUT = 18;
static const uint16_t PRESET = 19;
static const uint16_t CURRENT_RANGE = 20;  // RD6012P only
static const uint16_t BATTERY_MODE = 32;
static const uint16_t V_BAT = 33;
static const uint16_t TEMP_EXT_SIGN = 34;
static const uint16_t TEMP_EXT_VALUE = 35;
// 36, 37: external temperature in Fahrenheit (unused)
static const uint16_t AH_HI = 38;
static const uint16_t AH_LO = 39;
static const uint16_t WH_HI = 40;
static const uint16_t WH_LO = 41;
static const uint16_t YEAR = 48;  // 48..53: year, month, day, hour, minute, second
static const uint16_t TAKE_OK = 66;
static const uint16_t TAKE_OUT = 67;
static const uint16_t BOOT_POWER = 68;
static const uint16_t BUZZER = 69;
static const uint16_t LOGO = 70;
static const uint16_t LANGUAGE = 71;
static const uint16_t BACKLIGHT = 72;
static const uint16_t M0_V = 80;
static const uint16_t M0_I = 81;
static const uint16_t OVP = 82;  // M0 OVP = active over-voltage protection limit
static const uint16_t OCP = 83;  // M0 OCP = active over-current protection limit
}  // namespace reg

// Polled register blocks. Kept at <= 20 registers each: the stock Riden
// firmware is known to fail silently on larger reads.
static const uint16_t BLOCK_INFO_START = reg::MODEL_ID, BLOCK_INFO_COUNT = 4;        // 0..3
static const uint16_t BLOCK_STATUS_START = reg::TEMP_INT_SIGN, BLOCK_STATUS_COUNT = 17;  // 4..20
static const uint16_t BLOCK_BATTERY_START = reg::BATTERY_MODE, BLOCK_BATTERY_COUNT = 10;  // 32..41
static const uint16_t BLOCK_CONFIG_START = reg::TAKE_OK, BLOCK_CONFIG_COUNT = 18;        // 66..83
// Stored presets M1..M9 (4 registers each: V, I, OVP, OCP), read in two blocks.
static const uint16_t BLOCK_PRESET_A_START = 84, BLOCK_PRESET_A_COUNT = 20;  // M1..M5
static const uint16_t BLOCK_PRESET_B_START = 104, BLOCK_PRESET_B_COUNT = 16;  // M6..M9

static const uint16_t REGISTER_CACHE_SIZE = 120;  // registers 0..119
static const uint8_t NUM_PRESETS = 9;             // M1..M9 (M0 is the manual setting, see recall_writes)
inline uint16_t preset_register(uint8_t n) { return reg::M0_V + 4 * n; }  // n = 0..9

// Whether two writes (first register, count) must reach the PSU in the order they were requested.
// Output on/off and preset recall act on everything set before them; a setpoint and a protection
// limit can trip the PSU when swapped; writes that overlap depend on their order by definition.
inline bool write_order_matters(uint16_t a, size_t a_count, uint16_t b, size_t b_count) {
  if (a < b + b_count && b < a + a_count)
    return true;
  auto is_action = [](uint16_t r) { return r == reg::OUTPUT || r == reg::PRESET; };
  auto is_setpoint = [](uint16_t r) { return r == reg::V_SET || r == reg::I_SET; };
  if (is_action(a) || is_action(b))
    return true;
  return (is_setpoint(a) && b >= reg::M0_V) || (is_setpoint(b) && a >= reg::M0_V);
}

// The register holding the OVP (current = false) or OCP (current = true) limit that is in
// force. Recalling preset Mn (n >= 1, register 19) makes Mn's own limits active, and the PSU
// does not copy them into 82/83 (verified on an RD6030 with firmware 1.47). With M0 active,
// or before the preset has been read, it is 82/83.
inline uint16_t active_protection_register(const uint16_t *regs, const bool *valid, bool current) {
  const uint16_t fallback = current ? reg::OCP : reg::OVP;
  if (!valid[reg::PRESET])
    return fallback;
  const uint16_t n = regs[reg::PRESET];
  if (n < 1 || n > NUM_PRESETS)
    return fallback;
  const uint16_t r = preset_register(uint8_t(n)) + (current ? 3 : 2);
  return valid[r] ? r : fallback;
}

// The preset that is really active after the front panel could have been used. Register 19 only
// follows recalls over Modbus: a recall on the keypad leaves it as it was (0 after power-on, or the
// last one recalled over Modbus), and no other register up to 255 changes (measured on an RD6030 with
// firmware 1.47). What does tell them apart: a value set by hand on the panel copies the live V and I
// into M0 (the screen may go on showing the last preset), a recall doesn't.
// Returns 0..9, or PRESET_UNKNOWN if several presets have the live values. A guess in one case:
// setpoints written over Modbus that happen to be those of another preset.
static const uint8_t PRESET_UNKNOWN = 0xFF;
inline uint8_t infer_preset(const uint16_t *regs, const bool *valid) {
  auto live = [&](uint8_t n) {
    const uint16_t r = preset_register(n);
    return valid[r] && valid[r + 1] && regs[r] == regs[reg::V_SET] && regs[r + 1] == regs[reg::I_SET];
  };
  const uint8_t said = regs[reg::PRESET] <= NUM_PRESETS ? uint8_t(regs[reg::PRESET]) : 0;
  if (live(said))
    return said;
  if (live(0))
    return 0;
  uint8_t match = PRESET_UNKNOWN;
  for (uint8_t n = 1; n <= NUM_PRESETS; n++) {
    if (!live(n))
      continue;
    if (match != PRESET_UNKNOWN)
      return PRESET_UNKNOWN;
    match = n;
  }
  return match != PRESET_UNKNOWN ? match : said;  // none: setpoints written over Modbus since the recall
}

// The writes that recall preset n. For M1..M9 the PSU does the rest. M0 is the manual setting, which
// the PSU starts with: writing 0 to register 19 only changes the number shown, the setpoints stay
// those of the last preset (verified on an RD6030 with firmware 1.47), so M0's values are written
// too. As at a recall of M1..M9, the output goes off first unless "keep output on" is set. Limits go
// before setpoints that rise and after setpoints that fall, so an output left on doesn't trip.
// Setpoints written to registers 8/9 don't change M0's own V and I (80/81).
// Empty: M0 hasn't been read yet.
struct RegisterWrite {
  uint16_t reg;
  std::vector<uint16_t> values;
};
inline std::vector<RegisterWrite> recall_writes(const uint16_t *regs, const bool *valid, uint8_t n) {
  if (n != 0)
    return {{reg::PRESET, {n}}};
  for (uint16_t r = reg::M0_V; r <= reg::OCP; r++) {
    if (!valid[r])
      return {};
  }
  std::vector<RegisterWrite> out;
  if (!valid[reg::TAKE_OUT] || regs[reg::TAKE_OUT] != 1)
    out.push_back({reg::OUTPUT, {0}});
  out.push_back({reg::PRESET, {0}});
  const RegisterWrite setpoints{reg::V_SET, {regs[reg::M0_V], regs[reg::M0_I]}};
  const RegisterWrite limits{reg::OVP, {regs[reg::OVP], regs[reg::OCP]}};
  const bool falls = valid[reg::V_SET] && regs[reg::M0_V] < regs[reg::V_SET];
  out.push_back(falls ? setpoints : limits);
  out.push_back(falls ? limits : setpoints);
  return out;
}

// ---------------------------------------------------------------------------
// Model detection and value scaling
// ---------------------------------------------------------------------------
struct ModelInfo {
  const char *name;
  float v_div;   // output / set / battery voltage divisor
  float i_div;   // current divisor (RD6012P: for the 12 A range)
  float p_div;   // power divisor
  float v_in_div;
  float i_div_low_range;  // RD6012P 6 A range divisor, 0 if the model has no ranges
  float v_max;   // rated output voltage
  float i_max;   // rated output current
  bool known;
};

// IDs and scaling from morgendagen/riden-dongle and jesserockz/riden-modbus.
inline ModelInfo model_from_id(uint16_t id) {
  if (id >= 60060 && id <= 60064) return {"RD6006", 100, 1000, 100, 100, 0, 60, 6, true};
  if (id == 60065) return {"RD6006P", 1000, 10000, 1000, 100, 0, 60, 6, true};
  if (id == 60066) return {"RK6006", 100, 1000, 100, 100, 0, 60, 6, true};
  if (id >= 60120 && id <= 60124) return {"RD6012", 100, 100, 100, 100, 0, 60, 12, true};
  if (id >= 60125 && id <= 60129) return {"RD6012P", 1000, 1000, 1000, 100, 10000, 60, 12, true};
  if (id >= 60180 && id <= 60184) return {"RD6018", 100, 100, 100, 100, 0, 60, 18, true};
  if (id >= 60185 && id <= 60189) return {"RD6018P", 1000, 1000, 1000, 100, 0, 60, 18, true};
  if (id >= 60240 && id <= 60249) return {"RD6024", 100, 100, 100, 100, 0, 60, 24, true};
  if (id >= 60300 && id <= 60309) return {"RD6030", 100, 100, 100, 100, 0, 60, 30, true};
  // Unknown: the 0.01 V / 0.01 A / 0.01 W scaling used by most models.
  return {"unknown", 100, 100, 100, 100, 0, 60, 30, false};
}

// Effective current divisor (RD6012P switches resolution with the current range).
inline float current_divisor(const ModelInfo &m, uint16_t current_range) {
  if (m.i_div_low_range > 0 && current_range == 0) return m.i_div_low_range;
  return m.i_div;
}

// Limits of the Home Assistant number entities for a model: the same margins as the web UI
// (setpoints up to 2 % over the rating, OVP/OCP up to 10 %); the step is the model's
// resolution (RD6012P: its main range).
enum class NumberKind : uint8_t { NONE, VOLTAGE_SETPOINT, CURRENT_SETPOINT, OVP, OCP };
struct NumberLimits {
  float max;
  float step;
};
inline NumberLimits number_limits(const ModelInfo &m, NumberKind kind) {
  const bool voltage = kind == NumberKind::VOLTAGE_SETPOINT || kind == NumberKind::OVP;
  const bool protection = kind == NumberKind::OVP || kind == NumberKind::OCP;
  const float rated = voltage ? m.v_max : m.i_max;
  return {rated * (protection ? 1.1f : 1.02f), 1.0f / (voltage ? m.v_div : m.i_div)};
}

// Temperatures are stored as a sign register (0 = positive) followed by the magnitude.
inline float decode_temperature(uint16_t sign, uint16_t value) {
  return sign == 0 ? float(value) : -float(value);
}

// With no probe plugged in, the PSU reports impossible values: on an RD6030 (fw 1.47) mostly
// -191 C, and for a poll or two every few seconds exactly -89 C. No real reading is that cold.
static const float NO_PROBE_BELOW = -50.0f;
inline bool temperature_valid(float t) { return t >= NO_PROBE_BELOW; }

inline uint32_t combine32(uint16_t hi, uint16_t lo) { return (uint32_t(hi) << 16) | lo; }

// Convert a physical value to a register value, rounding to the nearest step
// and clamping into the 16-bit range.
inline uint16_t encode_scaled(float value, float divisor) {
  float raw = value * divisor + 0.5f;
  if (raw < 0.0f) return 0;
  if (raw > 65535.0f) return 65535;
  return uint16_t(raw);
}

// ---------------------------------------------------------------------------
// Modbus RTU framing
// ---------------------------------------------------------------------------
static const uint8_t FC_READ_HOLDING = 0x03;
static const uint8_t FC_WRITE_SINGLE = 0x06;
static const uint8_t FC_WRITE_MULTIPLE = 0x10;

inline uint16_t crc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++)
      crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  return crc;
}

inline void append_crc(std::vector<uint8_t> &frame) {
  uint16_t crc = crc16(frame.data(), frame.size());
  frame.push_back(crc & 0xFF);  // CRC is little-endian on the wire
  frame.push_back(crc >> 8);
}

inline std::vector<uint8_t> build_read(uint8_t addr, uint16_t start, uint16_t count) {
  std::vector<uint8_t> f{addr, FC_READ_HOLDING, uint8_t(start >> 8), uint8_t(start), uint8_t(count >> 8),
                         uint8_t(count)};
  append_crc(f);
  return f;
}

inline std::vector<uint8_t> build_write_single(uint8_t addr, uint16_t reg, uint16_t value) {
  std::vector<uint8_t> f{addr, FC_WRITE_SINGLE, uint8_t(reg >> 8), uint8_t(reg), uint8_t(value >> 8),
                         uint8_t(value)};
  append_crc(f);
  return f;
}

inline std::vector<uint8_t> build_write_multiple(uint8_t addr, uint16_t start, const std::vector<uint16_t> &values) {
  std::vector<uint8_t> f{addr,
                         FC_WRITE_MULTIPLE,
                         uint8_t(start >> 8),
                         uint8_t(start),
                         uint8_t(values.size() >> 8),
                         uint8_t(values.size()),
                         uint8_t(values.size() * 2)};
  for (uint16_t v : values) {
    f.push_back(v >> 8);
    f.push_back(v & 0xFF);
  }
  append_crc(f);
  return f;
}

// Length of a successful response for a request with the given function code.
inline size_t expected_response_length(uint8_t fc, uint16_t count) {
  return fc == FC_READ_HOLDING ? 5 + 2 * size_t(count) : 8;
}

enum class ParseResult {
  INCOMPLETE,  // keep reading
  OK,
  EXCEPTION,  // device answered with a Modbus exception
  BAD_CRC,
  MISMATCH,  // wrong address / function / byte count
};

// Validate the bytes received so far for a request (addr, fc, start, count).
// On OK for reads, the register values are stored in `out`.
// On EXCEPTION, the exception code is stored in `exception_code`.
inline ParseResult parse_response(const std::vector<uint8_t> &rx, uint8_t addr, uint8_t fc, uint16_t start,
                                  uint16_t count, std::vector<uint16_t> &out, uint8_t &exception_code) {
  if (rx.size() < 2) return ParseResult::INCOMPLETE;
  if (rx[0] != addr) return ParseResult::MISMATCH;
  if (rx[1] == (fc | 0x80)) {
    if (rx.size() < 5) return ParseResult::INCOMPLETE;
    if (crc16(rx.data(), 3) != uint16_t(rx[3] | (rx[4] << 8))) return ParseResult::BAD_CRC;
    exception_code = rx[2];
    return ParseResult::EXCEPTION;
  }
  if (rx[1] != fc) return ParseResult::MISMATCH;
  if (fc == FC_READ_HOLDING && rx.size() >= 3 && rx[2] != count * 2) return ParseResult::MISMATCH;
  size_t len = expected_response_length(fc, count);
  if (rx.size() < len) return ParseResult::INCOMPLETE;
  if (crc16(rx.data(), len - 2) != uint16_t(rx[len - 2] | (rx[len - 1] << 8))) return ParseResult::BAD_CRC;
  if (fc == FC_READ_HOLDING) {
    out.clear();
    for (uint16_t i = 0; i < count; i++)
      out.push_back(uint16_t(rx[3 + 2 * i] << 8) | rx[4 + 2 * i]);
  } else {
    // Write responses echo the start register.
    uint16_t echoed = uint16_t(rx[2] << 8) | rx[3];
    if (echoed != start) return ParseResult::MISMATCH;
  }
  return ParseResult::OK;
}

// Number of decimals that represent a divisor exactly (100 -> 2).
inline int decimals_for(float divisor) {
  int d = 0;
  while (divisor > 1.5f && d < 6) {
    divisor /= 10.0f;
    d++;
  }
  return d;
}

// Poll interval range accepted at runtime (web UI).
static const uint32_t POLL_INTERVAL_MIN_MS = 100;
static const uint32_t POLL_INTERVAL_MAX_MS = 10000;

// Stored by a completed firmware update, read and cleared at the next boot.
static const uint32_t OTA_RESUME_NONE = 0;
static const uint32_t OTA_RESUME_RELEASED = 0x52454C31;  // "REL1": keypad released
static const uint32_t OTA_RESUME_REMOTE = 0x52454D31;    // "REM1": remote control on

// How often measurements are reported to Home Assistant (0 = off).
static const size_t HA_REPORT_OPTIONS = 7;
static const uint32_t HA_REPORT_SECONDS[HA_REPORT_OPTIONS] = {0, 1, 10, 60, 600, 3600, 86400};
static const char *const HA_REPORT_LABELS[HA_REPORT_OPTIONS] = {"Off", "1s", "10s", "1min", "10min", "1h", "24h"};
// Index of a reporting interval in HA_REPORT_SECONDS, or -1.
inline int ha_report_index(uint32_t seconds) {
  for (size_t i = 0; i < HA_REPORT_OPTIONS; i++) {
    if (HA_REPORT_SECONDS[i] == seconds)
      return int(i);
  }
  return -1;
}

// While the keypad is released: how often one read checks that the PSU answers (0 = never).
// Each check locks the PSU keypad for about 3 s (measured on an RD6030, fw 1.47).
static const size_t RELEASED_CHECK_OPTIONS = 4;
static const uint32_t RELEASED_CHECK_SECONDS[RELEASED_CHECK_OPTIONS] = {0, 10, 60, 600};
static const char *const RELEASED_CHECK_LABELS[RELEASED_CHECK_OPTIONS] = {"Off", "10s", "1min", "10min"};
// Index of a check interval in RELEASED_CHECK_SECONDS, or -1.
inline int released_check_index(uint32_t seconds) {
  for (size_t i = 0; i < RELEASED_CHECK_OPTIONS; i++) {
    if (RELEASED_CHECK_SECONDS[i] == seconds)
      return int(i);
  }
  return -1;
}

// The setup hotspot's password (published in the docs). While the dongle's hotspot runs with it, or
// open, it is in setup mode: nothing reaches the PSU. An own password unlocks the hotspot.
static const char *const SETUP_HOTSPOT_PASSWORD = "ridenpsu";
inline bool hotspot_password_public(const char *password, size_t len) {
  return len == 0 || (len == 8 && memcmp(password, SETUP_HOTSPOT_PASSWORD, 8) == 0);
}

// A consistent copy of the hub state, safe to hand to another thread.
struct Snapshot {
  bool online{false};
  bool model_detected{false};
  bool paused{false};  // remote control paused so the PSU keypad can be used
  // Asked at least twice in a row without an answer. False while nothing asks (keypad released, check
  // off): then it is unknown whether the PSU is there.
  bool not_responding{false};
  bool setup_mode{false};  // the hotspot runs with the public password: no PSU access
  ModelInfo model{model_from_id(0)};
  uint16_t regs[REGISTER_CACHE_SIZE]{};
  bool valid[REGISTER_CACHE_SIZE]{};
  uint8_t address{1};
  uint32_t baud_rate{0};
  bool link_overridden{false};  // address/baud differ from the YAML (set via web UI)
  uint32_t update_interval_ms{0};
  uint32_t default_interval_ms{0};   // from the YAML
  bool interval_overridden{false};   // poll interval set via web UI
  float response_ms{0};              // average PSU round-trip time (request sent -> reply parsed)
  uint32_t ha_report_s{60};          // Home Assistant reporting interval, 0 = off
  uint32_t released_check_s{0};      // check interval while the keypad is released, 0 = off
  uint32_t requests_ok{0};
  uint32_t requests_failed{0};

  float current_div() const { return current_divisor(model, regs[reg::CURRENT_RANGE]); }
};

}  // namespace riden
}  // namespace esphome
