// Framework-independent part of the Riden web UI: JSON rendering of a hub
// snapshot and validation of control requests. Host unit-testable.
#pragma once

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../riden/riden_protocol.h"
#include "hardware_info.h"
#include "ip_settings.h"

namespace esphome {
namespace riden_web {

using riden::ModelInfo;
using riden::Snapshot;
namespace reg = riden::reg;

// ---------------------------------------------------------------------------
// Commands produced from validated requests, executed later on the main loop.
// ---------------------------------------------------------------------------
struct Command {
  enum Type : uint8_t {
    WRITE,       // write `values` starting at `reg`
    SYNC_CLOCK,  // push the time to the PSU clock
    SET_LINK,    // change Modbus address / baud rate
    RESET_LINK,  // back to the YAML link settings and poll interval
    SET_INTERVAL,  // change the poll interval (`interval_ms`)
    SET_HA_REPORT,  // Home Assistant reporting interval (`report_s`, 0 = off)
    SET_RELEASED_CHECK,  // check interval while the keypad is released (`report_s`, 0 = off)
    SET_LED_SWAP,  // `flag`: the status LED has red and green the other way round
    SET_HTTP,      // `flag`: HTTP is on next to HTTPS
    SET_AUTO_CHECK,  // `flag`: the dongle looks for new releases by itself
    SET_WIFI,    // store new WiFi credentials and reconnect
    SET_IP,      // `flag`: the fixed address `ip`, on trial; else DHCP
    SET_REST_API,       // `flag`: the REST API is on
    SET_MCP,            // `flag`: the MCP server is on
    SET_MCP_READ_ONLY,  // `flag`
    SET_MCP_VOLTAGE,    // the highest voltage MCP may set (`limit`, 0 = no limit)
    SET_MCP_CURRENT,    // the same for the current
    SET_AP_PASSWORD,  // store the own password (`password`, "" = back to the public one) and restart
    OPEN_PAIRING,     // let Home Assistant pair for a while
    SET_REMOTE,  // `flag`: true = remote control (keypad locked), false = paused (keypad usable)
    FW_CHECK,    // look for a newer firmware release now
    FW_INSTALL,  // download and install the newer release (the dongle restarts)
    REBOOT,      // reboot the dongle (the PSU's output is not affected)
    FACTORY_RESET,  // erase everything stored on the dongle, then reboot
  };
  Type type;
  uint16_t reg{0};
  std::vector<uint16_t> values{};
  uint8_t address{0};
  uint32_t baud_rate{0};
  uint32_t interval_ms{0};
  uint32_t report_s{0};
  std::string ssid{};
  std::string password{};
  bool flag{false};
  float limit{0};
  IpSettings ip{};
};

// Looks up a request parameter; returns false if absent.
using ParamGetter = std::function<bool(const char *name, std::string &value)>;

static const uint32_t ALLOWED_BAUD_RATES[] = {9600, 19200, 38400, 57600, 115200};

// ---------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------
// Minimal streaming JSON writer: a comma is due before anything that follows a
// complete value; a key is followed directly by its value.
class JsonWriter {
 public:
  void key(const char *k) {
    comma_();
    out_ += '"';
    out_ += k;
    out_ += "\":";
    need_comma_ = false;
  }
  void begin_object() { open_('{'); }
  void end_object() { close_('}'); }
  void begin_array() { open_('['); }
  void end_array() { close_(']'); }
  void null() { value_("null"); }
  void boolean(bool b) { value_(b ? "true" : "false"); }
  void number(double v, int decimals) {
    if (std::isnan(v) || std::isinf(v)) {
      value_("null");
      return;
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%.*f", decimals, v);
    value_(buf);
  }
  void integer(long long v) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%lld", v);
    value_(buf);
  }
  void string(const char *s) {
    comma_();
    out_ += '"';
    for (const char *p = s; *p; p++) {
      char c = *p;
      if (c == '"' || c == '\\') {
        out_ += '\\';
        out_ += c;
      } else if (static_cast<unsigned char>(c) < 0x20) {
        char buf[8];
        snprintf(buf, sizeof(buf), "\\u%04x", c);
        out_ += buf;
      } else {
        out_ += c;
      }
    }
    out_ += '"';
    need_comma_ = true;
  }
  // Inserts an already serialised JSON value.
  void raw_json(const std::string &json) { value_(json.c_str()); }
  const std::string &str() const { return out_; }

 private:
  void comma_() {
    if (need_comma_)
      out_ += ',';
  }
  void value_(const char *text) {
    comma_();
    out_ += text;
    need_comma_ = true;
  }
  void open_(char c) {
    comma_();
    out_ += c;
    need_comma_ = false;
  }
  void close_(char c) {
    out_ += c;
    need_comma_ = true;
  }
  std::string out_;
  bool need_comma_{false};
};

namespace detail {

inline bool has(const Snapshot &s, uint16_t r) { return r < riden::REGISTER_CACHE_SIZE && s.valid[r]; }

inline void scaled(JsonWriter &j, const Snapshot &s, const char *k, uint16_t r, float div, int dec) {
  j.key(k);
  if (has(s, r)) {
    j.number(s.regs[r] / div, dec);
  } else {
    j.null();
  }
}

inline void scaled32(JsonWriter &j, const Snapshot &s, const char *k, uint16_t r, float div, int dec) {
  j.key(k);
  if (has(s, r) && has(s, r + 1)) {
    j.number(riden::combine32(s.regs[r], s.regs[r + 1]) / div, dec);
  } else {
    j.null();
  }
}

inline void flag(JsonWriter &j, const Snapshot &s, const char *k, uint16_t r) {
  j.key(k);
  if (has(s, r)) {
    j.boolean(s.regs[r] != 0);
  } else {
    j.null();
  }
}

inline void raw(JsonWriter &j, const Snapshot &s, const char *k, uint16_t r) {
  j.key(k);
  if (has(s, r)) {
    j.integer(s.regs[r]);
  } else {
    j.null();
  }
}

inline void temperature(JsonWriter &j, const Snapshot &s, const char *k, uint16_t sign_reg) {
  j.key(k);
  float t = riden::decode_temperature(s.regs[sign_reg], s.regs[sign_reg + 1]);
  if (has(s, sign_reg) && has(s, sign_reg + 1) && riden::temperature_valid(t)) {
    j.number(t, 0);
  } else {
    j.null();
  }
}

}  // namespace detail

// The MCP server, and the limits it enforces. Defaults from the YAML, changed on the page.
struct McpConfig {
  bool enabled{false};
  bool read_only{false};
  float max_voltage{0};  // 0 = no limit beyond the PSU's own
  float max_current{0};
};

inline void write_mcp(JsonWriter &j, const McpConfig &mcp) {
  auto limit = [&j](const char *key, float value, int decimals) {
    j.key(key);
    if (value > 0) {
      j.number(value, decimals);
    } else {
      j.null();
    }
  };
  j.begin_object();
  j.key("enabled");
  j.boolean(mcp.enabled);
  j.key("read_only");
  j.boolean(mcp.read_only);
  limit("max_voltage", mcp.max_voltage, 3);
  limit("max_current", mcp.max_current, 4);
  j.end_object();
}

struct DongleInfo {
  const char *name{""};
  const char *esphome_version{""};
  const char *project_name{""};     // esphome: project: name, "" if not set
  const char *project_version{""};  // esphome: project: version (the release version)
  uint32_t uptime_s{0};
  bool has_rssi{false};
  int rssi{0};
  // WiFi (absent on builds without the wifi component, e.g. the host test build)
  bool wifi_available{false};
  bool wifi_connected{false};
  bool ap_active{false};
  std::string ssid{};
  std::string ip{};
  IpSettings network{};       // the addresses in use, all 0 when not known
  bool static_ip{false};      // chosen on the page, not from DHCP
  uint32_t ip_trial_s{0};     // left to reach the dongle at a new fixed address, 0: no trial
  bool rest_api{true};        // api/v1 is on
  const McpConfig *mcp{nullptr};  // nullptr: not in this build
  uint32_t boot_id{0};  // random, new at every start: the page reloads when it changes
  bool hotspot_own_password{false};  // an own password is set (else the public setup one)
  bool password_managed{false};  // the password also is the login, and one is wanted (require_password)
  bool password_missing{false};  // new dongle: locked until a password is set
  bool login{false};             // requests need a login
  std::string mac{};  // the dongle's WiFi MAC address, "aa:bb:cc:dd:ee:ff"
  // Internal RAM (heap) in bytes; heap_total 0: not known (host build)
  uint32_t heap_total{0};
  uint32_t heap_free{0};
  uint32_t heap_min_free{0};       // lowest since the start
  uint32_t heap_largest_block{0};  // much smaller than heap_free: fragmented
  float temperature{NAN};          // of the sensor on the dongle's board, °C; NAN: none
  const char *board{""};           // the board this firmware is built for, "" if not set
  const HardwareInfo *hardware{nullptr};
  const char *led{nullptr};  // what the status LED shows, e.g. "green"; nullptr: no colour LED
  bool led_swapped{false};   // it has red and green the other way round
  bool https_available{false};  // this firmware has HTTPS
  bool https_running{false};    // false for the first seconds, while the certificate is made
  bool http{true};              // HTTP is on as well (turned off, it still is on the hotspot)
  std::string https_fingerprint{};  // SHA-256 of the dongle's own authority, "" until it is made
  bool https_endorsed{false};       // that authority is signed by the vendor's
};

// "https" of the dongle: null when this firmware doesn't have it.
inline void write_https(JsonWriter &j, const DongleInfo &d) {
  j.key("https");
  if (!d.https_available) {
    j.null();
    return;
  }
  j.begin_object();
  j.key("running");
  j.boolean(d.https_running);
  j.key("http_enabled");
  j.boolean(d.http);
  j.key("ca_sha256");
  if (d.https_fingerprint.empty()) {
    j.null();
  } else {
    j.string(d.https_fingerprint.c_str());
  }
  j.key("endorsed");
  j.boolean(d.https_endorsed);
  j.end_object();
}

// "board" of the dongle: null when the build doesn't name it.
inline void write_board(JsonWriter &j, const DongleInfo &d) {
  j.key("board");
  if (d.board[0] == 0) {
    j.null();
  } else {
    j.string(d.board);
  }
}

// "temperature" of the dongle in °C: null without a sensor.
inline void write_temperature(JsonWriter &j, const DongleInfo &d) {
  j.key("temperature");
  if (std::isnan(d.temperature)) {
    j.null();
  } else {
    j.number(d.temperature, 1);
  }
}

// "memory" of the dongle, in bytes: null when not known.
inline void write_memory(JsonWriter &j, const DongleInfo &d) {
  j.key("memory");
  if (d.heap_total == 0) {
    j.null();
    return;
  }
  j.begin_object();
  j.key("total");
  j.integer(d.heap_total);
  j.key("free");
  j.integer(d.heap_free);
  j.key("min_free");
  j.integer(d.heap_min_free);
  j.key("largest_block");
  j.integer(d.heap_largest_block);
  j.end_object();
}

// Firmware updates (from the release manifest) and Home Assistant pairing.
struct FirmwareInfo {
  // Values of update::UpdateState.
  enum State : uint8_t { UNKNOWN = 0, NONE = 1, AVAILABLE = 2, INSTALLING = 3 };
  bool updates{false};  // an update source is configured
  bool upload{false};   // the page may send a firmware file
  uint8_t state{UNKNOWN};
  bool has_progress{false};
  float progress{0};  // percent while installing
  std::string current{};
  std::string latest{};  // "" until the first check
  std::string release_url{};
  std::string summary{};
  bool check_failed{false};  // the last look for a release failed (e.g. no internet access)
  bool automatic{true};      // the dongle looks for new releases by itself
  bool encryption{false};  // the API uses encryption (a key set by Home Assistant)
  bool ha_paired{false};   // a key has been set
  bool pairing_managed{false};   // Home Assistant can only pair while the page allows it
  uint32_t pairing_left_s{0};    // it may pair for this long (0: not now)
};

namespace detail {
// True if dotted version `candidate` is newer than `reference` ("2.0.10" > "2.0.9").
// Each part's leading digits count; anything after them (e.g. "-test") is ignored.
inline bool version_newer(const char *candidate, const char *reference) {
  while (true) {
    uint32_t a = 0, b = 0;
    while (*candidate >= '0' && *candidate <= '9')
      a = a * 10 + uint32_t(*candidate++ - '0');
    while (*reference >= '0' && *reference <= '9')
      b = b * 10 + uint32_t(*reference++ - '0');
    if (a != b)
      return a > b;
    while (*candidate != '\0' && *candidate != '.')
      candidate++;
    while (*reference != '\0' && *reference != '.')
      reference++;
    if (*candidate == '\0' && *reference == '\0')
      return false;
    if (*candidate == '.')
      candidate++;
    if (*reference == '.')
      reference++;
  }
}

inline const char *firmware_state_name(uint8_t state) {
  switch (state) {
    case FirmwareInfo::NONE:
      return "none";
    case FirmwareInfo::AVAILABLE:
      return "available";
    case FirmwareInfo::INSTALLING:
      return "installing";
    default:
      return "unknown";
  }
}
}  // namespace detail

// Renders the full UI state. Values that have not been read yet are null.
inline std::string render_state(const Snapshot &s, const DongleInfo &dongle, const FirmwareInfo &fw = FirmwareInfo{}) {
  using namespace detail;
  const ModelInfo &m = s.model;
  const float i_div = s.current_div();
  const int vd = riden::decimals_for(m.v_div);
  const int id = riden::decimals_for(i_div);
  const int pd = riden::decimals_for(m.p_div);

  JsonWriter j;
  j.begin_object();
  j.key("online");
  j.boolean(s.online);
  j.key("detected");
  j.boolean(s.model_detected);
  j.key("not_responding");
  j.boolean(s.not_responding);
  j.key("paused");
  j.boolean(s.paused);

  j.key("info");
  j.begin_object();
  j.key("model");
  if (s.model_detected) {
    j.string(m.known ? m.name : "unknown");
  } else {
    j.null();
  }
  raw(j, s, "model_id", reg::MODEL_ID);
  j.key("firmware");
  if (s.model_detected && has(s, reg::FIRMWARE)) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%u.%02u", s.regs[reg::FIRMWARE] / 100, s.regs[reg::FIRMWARE] % 100);
    j.string(buf);
  } else {
    j.null();
  }
  j.key("serial");
  if (s.model_detected && has(s, reg::SERIAL_HI) && has(s, reg::SERIAL_LO)) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%08lu",
             static_cast<unsigned long>(riden::combine32(s.regs[reg::SERIAL_HI], s.regs[reg::SERIAL_LO])));
    j.string(buf);
  } else {
    j.null();
  }
  j.key("v_max");
  j.number(m.v_max, 0);
  j.key("i_max");
  j.number(m.i_max, 0);
  j.key("v_decimals");
  j.integer(vd);
  j.key("i_decimals");
  j.integer(id);
  j.end_object();

  j.key("output");
  j.begin_object();
  scaled(j, s, "voltage", reg::V_OUT, m.v_div, vd);
  scaled(j, s, "current", reg::I_OUT, i_div, id);
  scaled32(j, s, "power", reg::P_OUT_HI, m.p_div, pd);
  scaled(j, s, "v_set", reg::V_SET, m.v_div, vd);
  scaled(j, s, "i_set", reg::I_SET, i_div, id);
  // The limits in force: a recalled preset's own, else M0's 82/83.
  scaled(j, s, "ovp", riden::active_protection_register(s.regs, s.valid, false), m.v_div, vd);
  scaled(j, s, "ocp", riden::active_protection_register(s.regs, s.valid, true), i_div, id);
  scaled(j, s, "v_in", reg::V_IN, m.v_in_div, 2);
  flag(j, s, "on", reg::OUTPUT);
  j.key("mode");
  if (has(s, reg::PROTECTION) && has(s, reg::OUTPUT) && has(s, reg::CV_CC)) {
    uint16_t prot = s.regs[reg::PROTECTION];
    j.string(prot == 1 ? "OVP" : prot == 2 ? "OCP" : s.regs[reg::OUTPUT] == 0 ? "OFF" : s.regs[reg::CV_CC] ? "CC" : "CV");
  } else {
    j.null();
  }
  raw(j, s, "preset", reg::PRESET);
  flag(j, s, "keypad_locked", reg::KEYPAD_LOCK);
  temperature(j, s, "temp_int", reg::TEMP_INT_SIGN);
  temperature(j, s, "temp_ext", reg::TEMP_EXT_SIGN);
  j.end_object();

  j.key("battery");
  j.begin_object();
  flag(j, s, "mode", reg::BATTERY_MODE);
  scaled(j, s, "voltage", reg::V_BAT, m.v_div, vd);
  scaled32(j, s, "ah", reg::AH_HI, 1000.0f, 3);
  scaled32(j, s, "wh", reg::WH_HI, 1000.0f, 3);
  j.end_object();

  j.key("settings");
  j.begin_object();
  flag(j, s, "buzzer", reg::BUZZER);
  raw(j, s, "backlight", reg::BACKLIGHT);
  raw(j, s, "language", reg::LANGUAGE);
  flag(j, s, "logo", reg::LOGO);
  flag(j, s, "boot_power", reg::BOOT_POWER);
  flag(j, s, "take_ok", reg::TAKE_OK);
  flag(j, s, "take_out", reg::TAKE_OUT);
  j.end_object();

  j.key("presets");
  j.begin_array();
  for (uint8_t n = 1; n <= riden::NUM_PRESETS; n++) {
    uint16_t base = riden::preset_register(n);
    if (!has(s, base) || !has(s, base + 3)) {
      j.null();
      continue;
    }
    j.begin_array();
    j.number(s.regs[base] / m.v_div, vd);
    j.number(s.regs[base + 1] / i_div, id);
    j.number(s.regs[base + 2] / m.v_div, vd);
    j.number(s.regs[base + 3] / i_div, id);
    j.end_array();
  }
  j.end_array();
  j.key("m0");  // the manual setting, in the same form
  if (has(s, reg::M0_V) && has(s, reg::OCP)) {
    j.begin_array();
    for (uint8_t k = 0; k < 4; k++)
      j.number(s.regs[reg::M0_V + k] / (k % 2 == 0 ? m.v_div : i_div), k % 2 == 0 ? vd : id);
    j.end_array();
  } else {
    j.null();
  }

  j.key("link");
  j.begin_object();
  j.key("address");
  j.integer(s.address);
  j.key("baud");
  j.integer(s.baud_rate);
  j.key("overridden");
  j.boolean(s.link_overridden);
  j.key("interval_ms");
  j.integer(s.update_interval_ms);
  j.key("interval_default_ms");
  j.integer(s.default_interval_ms);
  j.key("interval_overridden");
  j.boolean(s.interval_overridden);
  j.key("response_ms");
  j.number(s.response_ms, 1);
  j.key("ha_report_s");
  j.integer(s.ha_report_s);
  j.key("released_check_s");
  j.integer(s.released_check_s);
  j.key("ok");
  j.integer(s.requests_ok);
  j.key("failed");
  j.integer(s.requests_failed);
  j.end_object();

  j.key("dongle");
  j.begin_object();
  j.key("name");
  j.string(dongle.name);
  write_board(j, dongle);
  j.key("esphome");
  j.string(dongle.esphome_version);
  j.key("project");
  j.string(dongle.project_name);
  j.key("version");
  j.string(dongle.project_version);
  j.key("uptime");
  j.integer(dongle.uptime_s);
  j.key("boot");
  j.integer(dongle.boot_id);
  j.key("mac");
  j.string(dongle.mac.c_str());
  j.key("rssi");
  if (dongle.has_rssi) {
    j.integer(dongle.rssi);
  } else {
    j.null();
  }
  write_https(j, dongle);
  write_temperature(j, dongle);
  write_memory(j, dongle);
  j.key("led");
  if (dongle.led != nullptr) {
    j.begin_object();
    j.key("shows");
    j.string(dongle.led);
    j.key("swapped");
    j.boolean(dongle.led_swapped);
    j.end_object();
  } else {
    j.null();
  }
  j.end_object();

  j.key("firmware");
  j.begin_object();
  j.key("updates");
  j.boolean(fw.updates);
  j.key("state");
  j.string(firmware_state_name(fw.state));
  j.key("progress");
  if (fw.state == FirmwareInfo::INSTALLING && fw.has_progress) {
    j.number(fw.progress, 0);
  } else {
    j.null();
  }
  j.key("current");
  j.string(fw.current.c_str());
  j.key("latest");
  if (fw.latest.empty()) {
    j.null();
  } else {
    j.string(fw.latest.c_str());
  }
  j.key("release_url");
  j.string(fw.release_url.c_str());
  j.key("summary");
  j.string(fw.summary.c_str());
  j.key("check_failed");
  j.boolean(fw.check_failed);
  j.key("automatic");
  j.boolean(fw.automatic);
  j.key("upload");
  j.boolean(fw.upload);
  j.end_object();

  j.key("ha");
  j.begin_object();
  j.key("encryption");
  j.boolean(fw.encryption);
  j.key("paired");
  j.boolean(fw.ha_paired);
  j.key("pairing");  // null: Home Assistant can pair at any time
  if (fw.pairing_managed) {
    j.begin_object();
    j.key("open");
    j.boolean(fw.pairing_left_s != 0);
    j.key("seconds_left");
    j.integer(fw.pairing_left_s);
    j.end_object();
  } else {
    j.null();
  }
  j.end_object();

  j.key("access");
  j.begin_object();
  j.key("managed");
  j.boolean(dongle.password_managed);
  j.key("password_missing");
  j.boolean(dongle.password_missing);
  j.key("login");
  j.boolean(dongle.login);
  j.end_object();

  j.key("setup_mode");
  j.boolean(s.setup_mode);
  j.key("hotspot");
  j.begin_object();
  j.key("own_password");
  j.boolean(dongle.hotspot_own_password);
  j.key("active");
  j.boolean(dongle.ap_active);
  j.end_object();

  j.key("wifi");
  if (dongle.wifi_available) {
    j.begin_object();
    j.key("connected");
    j.boolean(dongle.wifi_connected);
    j.key("ap");
    j.boolean(dongle.ap_active);
    j.key("ssid");
    j.string(dongle.ssid.c_str());
    j.key("ip");
    j.string(dongle.ip.c_str());
    j.key("static");
    j.boolean(dongle.static_ip);
    j.key("trial_s");
    j.integer(dongle.ip_trial_s);
    const IpSettings &n = dongle.network;
    const std::pair<const char *, uint32_t> addresses[] = {
        {"netmask", n.netmask}, {"gateway", n.gateway}, {"dns1", n.dns1}, {"dns2", n.dns2}};
    for (const auto &a : addresses) {
      j.key(a.first);
      j.string(a.second != 0 ? format_ipv4(a.second).c_str() : "");
    }
    j.end_object();
  } else {
    j.null();
  }

  j.key("services");
  j.begin_object();
  j.key("rest_api");
  j.boolean(dongle.rest_api);
  j.key("mcp");
  if (dongle.mcp != nullptr) {
    write_mcp(j, *dongle.mcp);
  } else {
    j.null();
  }
  j.end_object();

  j.end_object();
  return j.str();
}

// ---------------------------------------------------------------------------
// Request validation
// ---------------------------------------------------------------------------
namespace detail {

inline bool parse_float(const std::string &text, float &out) {
  if (text.empty())
    return false;
  char *end = nullptr;
  out = strtof(text.c_str(), &end);
  return end != nullptr && *end == '\0' && std::isfinite(out);
}

inline bool parse_uint(const std::string &text, uint32_t &out) {
  if (text.empty())
    return false;
  char *end = nullptr;
  unsigned long v = strtoul(text.c_str(), &end, 10);
  if (end == nullptr || *end != '\0' || text[0] == '-')
    return false;
  out = static_cast<uint32_t>(v);
  return true;
}

inline bool parse_bool(const std::string &text, bool &out) {
  if (text == "1" || text == "true" || text == "on") {
    out = true;
    return true;
  }
  if (text == "0" || text == "false" || text == "off") {
    out = false;
    return true;
  }
  return false;
}

inline std::string fmt(const char *format, ...) {
  char buf[96];
  va_list args;
  va_start(args, format);
  vsnprintf(buf, sizeof(buf), format, args);
  va_end(args);
  return buf;
}

}  // namespace detail

// Limits accepted relative to the rated output. The PSU enforces its own limits;
// these only catch typos. Setpoints may exceed the rating slightly: an RD6030's
// factory presets hold 30.1 A.
static const float SETPOINT_HEADROOM = 1.02f;
static const float PROTECTION_HEADROOM = 1.1f;

// Validates a POST to api/set. Every present parameter becomes one command;
// nothing is queued unless all parameters are valid.
inline bool parse_set(const ParamGetter &get, const Snapshot &s, std::vector<Command> &out, std::string &error) {
  using namespace detail;
  struct Scaled {
    const char *name;
    uint16_t reg;
    bool voltage;
    float max;
  };
  const ModelInfo &m = s.model;
  const Scaled scaled_params[] = {
      {"voltage", reg::V_SET, true, m.v_max * SETPOINT_HEADROOM},
      {"current", reg::I_SET, false, m.i_max * SETPOINT_HEADROOM},
      {"ovp", reg::OVP, true, m.v_max * PROTECTION_HEADROOM},
      {"ocp", reg::OCP, false, m.i_max * PROTECTION_HEADROOM},
  };
  struct Flag {
    const char *name;
    uint16_t reg;
  };
  const Flag flags[] = {{"output", reg::OUTPUT},         {"buzzer", reg::BUZZER},   {"logo", reg::LOGO},
                        {"boot_power", reg::BOOT_POWER}, {"take_ok", reg::TAKE_OK}, {"take_out", reg::TAKE_OUT}};
  struct Ranged {
    const char *name;
    uint16_t reg;
    uint32_t min, max;
  };
  const Ranged ranged[] = {
      {"backlight", reg::BACKLIGHT, 0, 5},
      {"language", reg::LANGUAGE, 0, 15},
      {"recall", reg::PRESET, 0, riden::NUM_PRESETS},
  };

  std::vector<Command> cmds;
  std::string text;
  for (const auto &p : scaled_params) {
    if (!get(p.name, text))
      continue;
    if (!s.model_detected) {
      error = "power supply not connected";
      return false;
    }
    float v;
    if (!parse_float(text, v) || v < 0 || v > p.max + 1e-4f) {
      error = fmt("%s must be between 0 and %.2f", p.name, p.max);
      return false;
    }
    float div = p.voltage ? m.v_div : s.current_div();
    const uint16_t raw = riden::encode_scaled(v, div);
    cmds.push_back({Command::WRITE, p.reg, {raw}});
    // OVP/OCP: 82/83 take effect at once; with a preset recalled, update its copy too.
    if (p.reg == reg::OVP || p.reg == reg::OCP) {
      const uint16_t active = riden::active_protection_register(s.regs, s.valid, p.reg == reg::OCP);
      if (active != p.reg)
        cmds.push_back({Command::WRITE, active, {raw}});
    }
  }
  for (const auto &p : flags) {
    if (!get(p.name, text))
      continue;
    bool b;
    if (!parse_bool(text, b)) {
      error = fmt("%s must be 0 or 1", p.name);
      return false;
    }
    cmds.push_back({Command::WRITE, p.reg, {uint16_t(b ? 1 : 0)}});
  }
  for (const auto &p : ranged) {
    if (!get(p.name, text))
      continue;
    uint32_t v;
    if (!parse_uint(text, v) || v < p.min || v > p.max) {
      error = fmt("%s must be between %u and %u", p.name, unsigned(p.min), unsigned(p.max));
      return false;
    }
    if (p.reg == reg::PRESET) {
      const auto writes = riden::recall_writes(s.regs, s.valid, uint8_t(v));
      if (writes.empty()) {
        error = "M0 has not been read yet; try again in a few seconds";
        return false;
      }
      for (const auto &w : writes)
        cmds.push_back({Command::WRITE, w.reg, w.values});
      continue;
    }
    cmds.push_back({Command::WRITE, p.reg, {uint16_t(v)}});
  }
  if (get("sync_clock", text))
    cmds.push_back({Command::SYNC_CLOCK});
  // Everything above talks to the PSU; what follows does not.
  const bool needs_psu = !cmds.empty();
  if (get("ha_report", text)) {
    uint32_t v;
    if (!parse_uint(text, v) || riden::ha_report_index(v) < 0) {
      error = "ha_report must be one of 0, 1, 10, 60, 600, 3600, 86400 (seconds)";
      return false;
    }
    Command cmd{Command::SET_HA_REPORT};
    cmd.report_s = v;
    cmds.push_back(cmd);
  }
  if (get("released_check", text)) {
    uint32_t v;
    if (!parse_uint(text, v) || riden::released_check_index(v) < 0) {
      error = "released_check must be one of 0, 10, 60, 600 (seconds)";
      return false;
    }
    Command cmd{Command::SET_RELEASED_CHECK};
    cmd.report_s = v;
    cmds.push_back(cmd);
  }
  const std::pair<const char *, Command::Type> switches[] = {{"http", Command::SET_HTTP},
                                                             {"rest_api", Command::SET_REST_API},
                                                             {"mcp", Command::SET_MCP},
                                                             {"mcp_read_only", Command::SET_MCP_READ_ONLY}};
  for (const auto &p : switches) {
    if (!get(p.first, text))
      continue;
    bool b;
    if (!parse_bool(text, b)) {
      error = fmt("%s must be 0 or 1", p.first);
      return false;
    }
    Command cmd{p.second};
    cmd.flag = b;
    cmds.push_back(cmd);
  }
  // Empty: no limit. 0 is refused, so that nobody takes "no limit" for "nothing allowed".
  const std::pair<const char *, Command::Type> limits[] = {{"mcp_max_voltage", Command::SET_MCP_VOLTAGE},
                                                           {"mcp_max_current", Command::SET_MCP_CURRENT}};
  for (const auto &p : limits) {
    if (!get(p.first, text))
      continue;
    Command cmd{p.second};
    if (!text.empty() && (!parse_float(text, cmd.limit) || cmd.limit < 0.01f || cmd.limit > 1000)) {
      error = fmt("%s must be between 0.01 and 1000, or empty for no limit", p.first);
      return false;
    }
    cmds.push_back(cmd);
  }
  if (get("auto_check", text)) {
    bool b;
    if (!parse_bool(text, b)) {
      error = "auto_check must be 0 or 1";
      return false;
    }
    Command cmd{Command::SET_AUTO_CHECK};
    cmd.flag = b;
    cmds.push_back(cmd);
  }
  if (get("led_swap", text)) {
    bool b;
    if (!parse_bool(text, b)) {
      error = "led_swap must be 0 or 1";
      return false;
    }
    Command cmd{Command::SET_LED_SWAP};
    cmd.flag = b;
    cmds.push_back(cmd);
  }
  if (get("remote", text)) {
    bool b;
    if (!parse_bool(text, b)) {
      error = "remote must be 0 or 1";
      return false;
    }
    Command cmd{Command::SET_REMOTE};
    cmd.flag = b;
    cmds.push_back(cmd);
  }

  if (cmds.empty()) {
    error = "no known parameter";
    return false;
  }
  if (needs_psu && !s.online) {
    error = "power supply not connected";
    return false;
  }
  out.insert(out.end(), cmds.begin(), cmds.end());
  return true;
}

// Validates a POST to api/preset: n=1..9 plus v, i, ovp, ocp (all required).
inline bool parse_preset(const ParamGetter &get, const Snapshot &s, std::vector<Command> &out, std::string &error) {
  using namespace detail;
  if (!s.online || !s.model_detected) {
    error = "power supply not connected";
    return false;
  }
  std::string text;
  uint32_t n;
  if (!get("n", text) || !parse_uint(text, n) || n < 1 || n > riden::NUM_PRESETS) {
    error = "n must be between 1 and 9";
    return false;
  }
  const ModelInfo &m = s.model;
  struct Field {
    const char *name;
    bool voltage;
    float max;
  };
  const Field fields[] = {
      {"v", true, m.v_max * SETPOINT_HEADROOM},
      {"i", false, m.i_max * SETPOINT_HEADROOM},
      {"ovp", true, m.v_max * PROTECTION_HEADROOM},
      {"ocp", false, m.i_max * PROTECTION_HEADROOM},
  };
  std::vector<uint16_t> values;
  for (const auto &f : fields) {
    float v;
    if (!get(f.name, text) || !parse_float(text, v) || v < 0 || v > f.max + 1e-4f) {
      error = fmt("%s must be between 0 and %.2f", f.name, f.max);
      return false;
    }
    values.push_back(riden::encode_scaled(v, f.voltage ? m.v_div : s.current_div()));
  }
  out.push_back({Command::WRITE, riden::preset_register(uint8_t(n)), values});
  return true;
}

// Validates a POST to api/link: address and/or baud and/or interval (ms), or reset=1.
// The interval alone doesn't touch the link (no reconnect).
inline bool parse_link(const ParamGetter &get, const Snapshot &s, std::vector<Command> &out, std::string &error) {
  using namespace detail;
  std::string text;
  if (get("reset", text)) {
    out.push_back({Command::RESET_LINK});
    return true;
  }
  Command cmd{Command::SET_LINK};
  cmd.address = s.address;
  cmd.baud_rate = s.baud_rate;
  bool any = false;
  uint32_t v;
  Command interval{Command::SET_INTERVAL};
  if (get("interval", text)) {
    if (!parse_uint(text, v) || v < riden::POLL_INTERVAL_MIN_MS || v > riden::POLL_INTERVAL_MAX_MS) {
      error = "interval must be between " + std::to_string(riden::POLL_INTERVAL_MIN_MS) + " and " +
              std::to_string(riden::POLL_INTERVAL_MAX_MS) + " ms";
      return false;
    }
    interval.interval_ms = v;
  }
  if (get("address", text)) {
    if (!parse_uint(text, v) || v < 1 || v > 247) {
      error = "address must be between 1 and 247";
      return false;
    }
    cmd.address = uint8_t(v);
    any = true;
  }
  if (get("baud", text)) {
    bool allowed = false;
    if (parse_uint(text, v)) {
      for (uint32_t b : ALLOWED_BAUD_RATES)
        allowed |= b == v;
    }
    if (!allowed) {
      error = "baud must be one of 9600, 19200, 38400, 57600, 115200";
      return false;
    }
    cmd.baud_rate = v;
    any = true;
  }
  if (!any && interval.interval_ms == 0) {
    error = "no known parameter";
    return false;
  }
  // Only reconnect when the address or baud rate actually change.
  if (any && (cmd.address != s.address || cmd.baud_rate != s.baud_rate))
    out.push_back(cmd);
  if (interval.interval_ms != 0)
    out.push_back(interval);
  return true;
}

// Validates a POST to api/wifi:
//   ssid (1-32 bytes) and password (empty for an open network, else 8-64 characters as WPA2 requires), or
//   ap_password: the dongle's own password (8-63 printable characters, not the public one), or
//   dhcp=1: get the IP address from the network, or
//   ip, netmask, gateway, and optionally dns1 and dns2: a fixed address, on trial at first (ip_settings.h), or
//   ap_password_reset=1: back to the public setup password; not if that password is the login too (`managed`).
// The password can be stored on builds without WiFi too (the host test build).
inline bool parse_wifi(const ParamGetter &get, bool wifi_available, bool managed, std::vector<Command> &out,
                       std::string &error) {
  std::string text;
  if (get("ap_password_reset", text)) {
    bool b;
    if (!detail::parse_bool(text, b) || !b) {
      error = "ap_password_reset must be 1";
      return false;
    }
    if (managed) {
      error = "the password can only be changed, not removed (a factory reset starts over)";
      return false;
    }
    Command cmd{Command::SET_AP_PASSWORD};
    out.push_back(cmd);
    return true;
  }
  if (get("ap_password", text)) {
    if (text.size() < 8 || text.size() > 63) {
      error = "the password must be 8 to 63 characters";
      return false;
    }
    for (char c : text) {
      if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7e) {
        error = "the password may only use printable ASCII characters";
        return false;
      }
    }
    if (riden::hotspot_password_public(text.c_str(), text.size())) {
      error = std::string("choose a password other than the public setup password ") + riden::SETUP_HOTSPOT_PASSWORD;
      return false;
    }
    Command cmd{Command::SET_AP_PASSWORD};
    cmd.password = text;
    out.push_back(cmd);
    return true;
  }
  if (!wifi_available) {
    error = "WiFi is not available on this build";
    return false;
  }
  if (get("dhcp", text)) {
    bool b;
    if (!detail::parse_bool(text, b) || !b) {
      error = "dhcp must be 1";
      return false;
    }
    out.push_back({Command::SET_IP});
    return true;
  }
  if (get("ip", text)) {
    Command cmd{Command::SET_IP};
    cmd.flag = true;
    struct {
      const char *name;
      uint32_t *value;
      bool required;
    } const fields[] = {{"ip", &cmd.ip.ip, true},
                        {"netmask", &cmd.ip.netmask, true},
                        {"gateway", &cmd.ip.gateway, true},
                        {"dns1", &cmd.ip.dns1, false},
                        {"dns2", &cmd.ip.dns2, false}};
    for (const auto &f : fields) {
      const bool given = get(f.name, text) && !text.empty();
      if (given ? !parse_ipv4(text, *f.value) : f.required) {
        error = std::string(f.name) + " must be an IPv4 address like 192.168.1.50";
        return false;
      }
    }
    error = check_ip_settings(cmd.ip);
    if (!error.empty())
      return false;
    out.push_back(cmd);
    return true;
  }
  std::string ssid, password;
  if (!get("ssid", ssid) || ssid.empty() || ssid.size() > 32) {
    error = "ssid must be 1 to 32 characters";
    return false;
  }
  get("password", password);
  if (!password.empty() && (password.size() < 8 || password.size() > 64)) {
    error = "password must be empty (open network) or 8 to 64 characters";
    return false;
  }
  Command cmd{Command::SET_WIFI};
  cmd.ssid = ssid;
  cmd.password = password;
  out.push_back(cmd);
  return true;
}

// Validates a POST to api/firmware: check=1 (look for a release now) or install=1.
// Returns the HTTP status: 200, 400 (bad request) or 409 (nothing to install now).
inline int parse_firmware(const ParamGetter &get, const FirmwareInfo &fw, std::vector<Command> &out,
                          std::string &error) {
  if (!fw.updates) {
    error = "firmware updates are not configured on this build";
    return 409;
  }
  std::string text;
  bool flag = false;
  if (get("install", text)) {
    if (!detail::parse_bool(text, flag) || !flag) {
      error = "install must be 1";
      return 400;
    }
    if (fw.state == FirmwareInfo::INSTALLING) {
      error = "an update is already being installed";
      return 409;
    }
    if (fw.state != FirmwareInfo::AVAILABLE) {
      error = "no newer firmware is known; check first";
      return 409;
    }
    out.push_back({Command::FW_INSTALL});
    return 200;
  }
  if (get("check", text)) {
    if (!detail::parse_bool(text, flag) || !flag) {
      error = "check must be 1";
      return 400;
    }
    if (fw.state == FirmwareInfo::INSTALLING) {
      error = "an update is being installed";
      return 409;
    }
    out.push_back({Command::FW_CHECK});
    return 200;
  }
  error = "use check=1 or install=1";
  return 400;
}

}  // namespace riden_web
}  // namespace esphome
