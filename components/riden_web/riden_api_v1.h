// REST API v1 for integrations: <path>/api/v1/... with JSON in and out, SI units and
// stable names. Framework-independent; host unit-testable. The MCP server (riden_mcp.h)
// is built on the same requests. The reference is docs/api.md (and docs/openapi.yaml).
//
//   GET  api/v1/                      index (API version, endpoints)
//   GET  api/v1/status                measurements and output state
//   GET  api/v1/info                  model, ratings and accepted ranges, dongle, MCP settings
//   GET  api/v1/presets               presets M1..M9, then M0 (the manual setting) as slot 0
//   GET  api/v1/settings              PSU menu settings
//   GET  api/v1/history               RAM history, paged: after=<seq>, limit=<n>; aggregate=1: 5 min steps, 24 h
//   GET  api/v1/certificate           the dongle's authority for HTTPS, PEM; POST: the same, signed by the vendor (riden_web.cpp)
//   POST api/v1/output                voltage, current, ovp, ocp, enabled (any subset)
//   POST api/v1/settings              buzzer, backlight, language, boot_logo, output_on_power_up,
//                                     confirm_preset_recall, keep_output_on_recall
//   POST api/v1/presets/<n>           voltage, current, ovp, ocp (all required)
//   POST api/v1/presets/<n>/recall
//   POST api/v1/remote                enabled (false releases the PSU keypad)
//   POST api/v1/clock/sync
//
// POST bodies are a JSON object (Content-Type: application/json) or form/query parameters
// with the same names. Writes are queued and applied on the next poll: 202 {"ok":true}.
// Errors: {"ok":false,"error":"..."} with 400 (invalid request), 404, 405, or 409 (the PSU
// is not reachable now: not connected, or remote control is off).
#pragma once

#include <map>
#include <string>
#include <vector>

#include "history.h"
#include "json_reader.h"
#include "riden_web_api.h"

namespace esphome {
namespace riden_web {

static const int API_VERSION = 1;

// What the API reports about the MCP endpoint (and the MCP limits it enforces).
struct McpConfig {
  bool enabled{false};
  bool read_only{false};
  float max_voltage{0};  // 0 = no limit beyond the PSU's own
  float max_current{0};
};

// Ranges accepted for the output, from the model (and the MCP caps, if given).
struct OutputLimits {
  float voltage_max, current_max, ovp_max, ocp_max;
  float voltage_step, current_step;
};

inline OutputLimits output_limits(const Snapshot &s, float cap_voltage = 0, float cap_current = 0) {
  const ModelInfo &m = s.model;
  OutputLimits l{m.v_max * SETPOINT_HEADROOM, m.i_max * SETPOINT_HEADROOM, m.v_max * PROTECTION_HEADROOM,
                 m.i_max * PROTECTION_HEADROOM, 1.0f / m.v_div, 1.0f / s.current_div()};
  if (cap_voltage > 0 && cap_voltage < l.voltage_max)
    l.voltage_max = cap_voltage;
  if (cap_current > 0 && cap_current < l.current_max)
    l.current_max = cap_current;
  return l;
}

namespace v1 {

using detail::has;

// A true/false field as json_field_text() takes it: 1 counts as true.
inline bool json_true(const JsonValue *v) {
  return v != nullptr && ((v->is(JsonValue::BOOL) && v->boolean) || (v->is(JsonValue::NUMBER) && v->number == 1));
}

inline void write_limits(JsonWriter &j, const Snapshot &s, const OutputLimits &l) {
  const int vd = riden::decimals_for(s.model.v_div);
  const int id = riden::decimals_for(s.current_div());
  j.begin_object();
  j.key("voltage_max");
  j.number(l.voltage_max, vd);
  j.key("current_max");
  j.number(l.current_max, id);
  j.key("ovp_max");
  j.number(l.ovp_max, vd);
  j.key("ocp_max");
  j.number(l.ocp_max, id);
  j.key("voltage_step");
  j.number(l.voltage_step, vd);
  j.key("current_step");
  j.number(l.current_step, id);
  j.end_object();
}

// The status object (GET api/v1/status, MCP get_status). Values not read yet are null, also while
// `connected` is false; while `remote_control` is false they are the last ones read.
inline void write_status(JsonWriter &j, const Snapshot &s) {
  using namespace detail;
  const ModelInfo &m = s.model;
  const float i_div = s.current_div();
  const int vd = riden::decimals_for(m.v_div);
  const int id = riden::decimals_for(i_div);
  const int pd = riden::decimals_for(m.p_div);
  j.begin_object();
  j.key("connected");
  j.boolean(s.online);
  j.key("remote_control");
  j.boolean(!s.paused);
  j.key("model");
  if (s.model_detected) {
    j.string(m.known ? m.name : "unknown");
  } else {
    j.null();
  }

  j.key("output");
  j.begin_object();
  flag(j, s, "enabled", reg::OUTPUT);
  j.key("mode");
  if (has(s, reg::PROTECTION) && has(s, reg::OUTPUT) && has(s, reg::CV_CC)) {
    const uint16_t prot = s.regs[reg::PROTECTION];
    j.string(prot == 1   ? "OVP"
             : prot == 2 ? "OCP"
             : s.regs[reg::OUTPUT] == 0 ? "OFF"
             : s.regs[reg::CV_CC]       ? "CC"
                                        : "CV");
  } else {
    j.null();
  }
  scaled(j, s, "voltage", reg::V_OUT, m.v_div, vd);
  scaled(j, s, "current", reg::I_OUT, i_div, id);
  scaled32(j, s, "power", reg::P_OUT_HI, m.p_div, pd);
  j.end_object();

  j.key("setpoint");
  j.begin_object();
  scaled(j, s, "voltage", reg::V_SET, m.v_div, vd);
  scaled(j, s, "current", reg::I_SET, i_div, id);
  j.end_object();

  j.key("protection");
  j.begin_object();
  scaled(j, s, "ovp", riden::active_protection_register(s.regs, s.valid, false), m.v_div, vd);
  scaled(j, s, "ocp", riden::active_protection_register(s.regs, s.valid, true), i_div, id);
  j.key("tripped");
  if (has(s, reg::PROTECTION) && (s.regs[reg::PROTECTION] == 1 || s.regs[reg::PROTECTION] == 2)) {
    j.string(s.regs[reg::PROTECTION] == 1 ? "OVP" : "OCP");
  } else {
    j.null();
  }
  j.end_object();

  scaled(j, s, "input_voltage", reg::V_IN, m.v_in_div, 2);
  j.key("temperature");
  j.begin_object();
  temperature(j, s, "internal", reg::TEMP_INT_SIGN);
  temperature(j, s, "probe", reg::TEMP_EXT_SIGN);
  j.end_object();
  j.key("energy");
  j.begin_object();
  scaled32(j, s, "charge_ah", reg::AH_HI, 1000.0f, 3);
  scaled32(j, s, "energy_wh", reg::WH_HI, 1000.0f, 3);
  j.end_object();
  j.key("battery");
  j.begin_object();
  flag(j, s, "mode", reg::BATTERY_MODE);
  scaled(j, s, "voltage", reg::V_BAT, m.v_div, vd);
  j.end_object();
  raw(j, s, "preset", reg::PRESET);
  flag(j, s, "keypad_locked", reg::KEYPAD_LOCK);
  j.end_object();
}

// [{"slot":1,"voltage":…,"current":…,"ovp":…,"ocp":…}, …]; values null until read. M0 (slot 0)
// comes last: it was added later, and clients may count on M1 being the first.
inline void write_presets(JsonWriter &j, const Snapshot &s) {
  const ModelInfo &m = s.model;
  const float i_div = s.current_div();
  const int vd = riden::decimals_for(m.v_div);
  const int id = riden::decimals_for(i_div);
  j.begin_array();
  for (uint8_t slot = 1; slot <= riden::NUM_PRESETS + 1; slot++) {
    const uint8_t n = slot <= riden::NUM_PRESETS ? slot : 0;
    const uint16_t base = riden::preset_register(n);
    const bool known = s.model_detected && has(s, base) && has(s, base + 3);
    j.begin_object();
    j.key("slot");
    j.integer(n);
    const char *names[4] = {"voltage", "current", "ovp", "ocp"};
    for (int k = 0; k < 4; k++) {
      j.key(names[k]);
      if (known) {
        j.number(s.regs[base + k] / (k % 2 == 0 ? m.v_div : i_div), k % 2 == 0 ? vd : id);
      } else {
        j.null();
      }
    }
    j.end_object();
  }
  j.end_array();
}

inline void write_settings(JsonWriter &j, const Snapshot &s) {
  using namespace detail;
  j.begin_object();
  flag(j, s, "buzzer", reg::BUZZER);
  raw(j, s, "backlight", reg::BACKLIGHT);
  raw(j, s, "language", reg::LANGUAGE);
  flag(j, s, "boot_logo", reg::LOGO);
  flag(j, s, "output_on_power_up", reg::BOOT_POWER);
  flag(j, s, "confirm_preset_recall", reg::TAKE_OK);
  flag(j, s, "keep_output_on_recall", reg::TAKE_OUT);
  j.end_object();
}

inline std::string render_info(const Snapshot &s, const DongleInfo &d, const McpConfig &mcp) {
  using namespace detail;
  JsonWriter j;
  j.begin_object();
  j.key("api_version");
  j.integer(API_VERSION);
  j.key("psu");
  j.begin_object();
  j.key("model");
  if (s.model_detected) {
    j.string(s.model.known ? s.model.name : "unknown");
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
  j.key("rated_voltage");
  j.number(s.model.v_max, 0);
  j.key("rated_current");
  j.number(s.model.i_max, 0);
  j.end_object();
  j.key("limits");
  write_limits(j, s, output_limits(s));
  j.key("dongle");
  j.begin_object();
  j.key("name");
  j.string(d.name);
  write_board(j, d);
  j.key("version");
  j.string(d.project_version);
  j.key("esphome");
  j.string(d.esphome_version);
  j.key("mac");
  j.string(d.mac.c_str());
  j.key("uptime_s");
  j.integer(d.uptime_s);
  j.key("rssi");
  if (d.has_rssi) {
    j.integer(d.rssi);
  } else {
    j.null();
  }
  j.key("ip");
  if (d.ip.empty()) {
    j.null();
  } else {
    j.string(d.ip.c_str());
  }
  write_https(j, d);
  write_temperature(j, d);
  write_memory(j, d);
  write_hardware(j, d.hardware != nullptr ? *d.hardware : HardwareInfo{});
  j.end_object();
  j.key("mcp");
  j.begin_object();
  j.key("enabled");
  j.boolean(mcp.enabled);
  j.key("read_only");
  j.boolean(mcp.read_only);
  j.key("max_voltage");
  if (mcp.max_voltage > 0) {
    j.number(mcp.max_voltage, 3);
  } else {
    j.null();
  }
  j.key("max_current");
  if (mcp.max_current > 0) {
    j.number(mcp.max_current, 4);
  } else {
    j.null();
  }
  j.end_object();
  j.end_object();
  return j.str();
}

inline std::string error_body(const std::string &error) {
  JsonWriter j;
  j.begin_object();
  j.key("ok");
  j.boolean(false);
  j.key("error");
  j.string(error.c_str());
  j.end_object();
  return j.str();
}

// ---------------------------------------------------------------------------
// Writes: v1 names are mapped onto the web UI's request parsers (riden_web_api.h).
// ---------------------------------------------------------------------------
enum FieldKind : uint8_t { NUMBER, BOOLEAN, INTEGER };
struct Field {
  const char *name;    // v1 name
  const char *legacy;  // parameter name of the web UI's parser
  FieldKind kind;
};

static const Field OUTPUT_FIELDS[] = {{"voltage", "voltage", NUMBER},
                                      {"current", "current", NUMBER},
                                      {"ovp", "ovp", NUMBER},
                                      {"ocp", "ocp", NUMBER},
                                      {"enabled", "output", BOOLEAN}};
static const Field SETTINGS_FIELDS[] = {{"buzzer", "buzzer", BOOLEAN},
                                        {"backlight", "backlight", INTEGER},
                                        {"language", "language", INTEGER},
                                        {"boot_logo", "logo", BOOLEAN},
                                        {"output_on_power_up", "boot_power", BOOLEAN},
                                        {"confirm_preset_recall", "take_ok", BOOLEAN},
                                        {"keep_output_on_recall", "take_out", BOOLEAN}};
static const Field PRESET_FIELDS[] = {
    {"voltage", "v", NUMBER}, {"current", "i", NUMBER}, {"ovp", "ovp", NUMBER}, {"ocp", "ocp", NUMBER}};
static const Field REMOTE_FIELDS[] = {{"enabled", "remote", BOOLEAN}};

inline std::string field_names(const Field *fields, size_t n) {
  std::string out;
  for (size_t k = 0; k < n; k++) {
    if (k != 0)
      out += k + 1 == n ? " or " : ", ";
    out += fields[k].name;
  }
  return out;
}

// One value from a JSON body, as the text the web UI's parsers take.
inline bool json_field_text(const JsonValue &v, const Field &f, std::string &out, std::string &error) {
  switch (f.kind) {
    case BOOLEAN:
      if (v.is(JsonValue::BOOL)) {
        out = v.boolean ? "1" : "0";
        return true;
      }
      if (v.is(JsonValue::NUMBER) && (v.number == 0 || v.number == 1)) {
        out = v.number != 0 ? "1" : "0";
        return true;
      }
      error = std::string(f.name) + " must be true or false";
      return false;
    case INTEGER:
      if (v.is(JsonValue::NUMBER) && v.number >= 0 && v.number == double(long(v.number))) {
        out = std::to_string(long(v.number));
        return true;
      }
      error = std::string(f.name) + " must be a whole number";
      return false;
    default:
      if (v.is(JsonValue::NUMBER)) {
        out = v.text;
        return true;
      }
      error = std::string(f.name) + " must be a number";
      return false;
  }
}

// Collects the request's fields under their web UI names. A JSON body may hold only the
// listed fields; with form parameters, unknown names are ignored.
inline bool collect(const JsonValue *json, const ParamGetter *form, const Field *fields, size_t n,
                    std::map<std::string, std::string> &out, std::string &error) {
  if (json != nullptr) {
    if (!json->is(JsonValue::OBJECT)) {
      error = "the body must be a JSON object";
      return false;
    }
    for (size_t k = 0; k < json->keys.size(); k++) {
      const Field *f = nullptr;
      for (size_t x = 0; x < n; x++) {
        if (json->keys[k] == fields[x].name)
          f = &fields[x];
      }
      if (f == nullptr) {
        error = "unknown field '" + json->keys[k] + "' (expected " + field_names(fields, n) + ")";
        return false;
      }
      std::string text;
      if (!json_field_text(json->values[k], *f, text, error))
        return false;
      out[f->legacy] = text;
    }
    return true;
  }
  if (form != nullptr) {
    for (size_t x = 0; x < n; x++) {
      std::string text;
      if (!(*form)(fields[x].name, text))
        continue;
      if (fields[x].kind == BOOLEAN) {
        bool b;
        if (!detail::parse_bool(text, b)) {
          error = std::string(fields[x].name) + " must be true or false";
          return false;
        }
        text = b ? "1" : "0";
      }
      out[fields[x].legacy] = text;
    }
  }
  return true;
}

inline ParamGetter map_getter(const std::map<std::string, std::string> &m) {
  return [&m](const char *name, std::string &value) {
    auto it = m.find(name);
    if (it == m.end())
      return false;
    value = it->second;
    return true;
  };
}

// The web UI parsers name their own parameters in errors ("v must be ..."): use the v1 names.
inline void rename_error(std::string &error, const Field *fields, size_t n) {
  for (size_t x = 0; x < n; x++) {
    const std::string legacy = std::string(fields[x].legacy) + " ";
    if (error.compare(0, legacy.size(), legacy) == 0 && strcmp(fields[x].legacy, fields[x].name) != 0) {
      error = std::string(fields[x].name) + error.substr(legacy.size() - 1);
      return;
    }
  }
}

inline int psu_unavailable(const Snapshot &s, std::string &error) {
  if (s.paused) {
    error = "remote control is off (the PSU keypad is released for front-panel use); "
            "turn it on first: POST api/v1/remote {\"enabled\":true}";
    return 409;
  }
  if (!s.online || !s.model_detected) {
    error = "power supply not connected";
    return 409;
  }
  return 0;
}

// The write routes, shared with the MCP tools. `route` is "output", "settings", "remote",
// "presets/<n>", "presets/<n>/recall" or "clock/sync". Returns the HTTP status:
// 202 (queued), 400, 404 or 409.
inline int write(const std::string &route, const JsonValue *json, const ParamGetter *form, const Snapshot &s,
                 std::vector<Command> &out, std::string &error) {
  std::map<std::string, std::string> legacy;
  const Field *fields = nullptr;
  size_t n = 0;
  bool preset = false;
  if (route == "output") {
    fields = OUTPUT_FIELDS;
    n = sizeof(OUTPUT_FIELDS) / sizeof(Field);
  } else if (route == "settings") {
    fields = SETTINGS_FIELDS;
    n = sizeof(SETTINGS_FIELDS) / sizeof(Field);
  } else if (route == "remote") {
    fields = REMOTE_FIELDS;
    n = 1;
  } else if (route == "clock/sync") {
    legacy["sync_clock"] = "1";
  } else if (route.compare(0, 8, "presets/") == 0) {
    std::string rest = route.substr(8);
    const size_t slash = rest.find('/');
    const std::string slot = rest.substr(0, slash);
    const std::string action = slash == std::string::npos ? "" : rest.substr(slash + 1);
    uint32_t number;
    if (!detail::parse_uint(slot, number) || (action != "" && action != "recall")) {
      error = "not found";
      return 404;
    }
    if (number > riden::NUM_PRESETS || (number == 0 && action != "recall")) {
      error = number == 0 ? "M0 is the manual setting: it is stored by the PSU's keypad" : "preset slot must be between 1 and 9";
      return 404;
    }
    if (action == "recall") {
      legacy["recall"] = slot;
    } else {
      fields = PRESET_FIELDS;
      n = sizeof(PRESET_FIELDS) / sizeof(Field);
      legacy["n"] = slot;
      preset = true;
    }
  } else {
    error = "not found";
    return 404;
  }

  if (fields != nullptr) {
    if (!collect(json, form, fields, n, legacy, error))
      return 400;
    if (legacy.size() == (preset ? 1u : 0u)) {
      error = (preset ? "give voltage, current, ovp and ocp" : "no field given; expected " + field_names(fields, n));
      return 400;
    }
  } else if (json != nullptr && !(json->is(JsonValue::OBJECT) && json->keys.empty())) {
    error = "this request takes no fields";
    return 400;
  }
  // Invalid values are reported (400) even while the PSU can't be reached (409): validate
  // as if it were connected, once the model (and so the ranges) is known.
  const ParamGetter get = map_getter(legacy);
  std::string unavailable;
  const int status = route == "remote" ? 0 : psu_unavailable(s, unavailable);
  if (status != 0 && !s.model_detected) {
    error = unavailable;
    return status;
  }
  Snapshot probe = s;
  probe.online = true;
  std::vector<Command> commands;
  const bool ok = preset ? parse_preset(get, probe, commands, error) : parse_set(get, probe, commands, error);
  if (!ok) {
    if (fields != nullptr)
      rename_error(error, fields, n);
    return 400;
  }
  if (status != 0) {
    error = unavailable;
    return status;
  }
  out.insert(out.end(), commands.begin(), commands.end());
  return 202;
}

}  // namespace v1

// Handles a request below api/v1 (`route` without the leading "/", e.g. "status").
// `history` must stay locked by the caller during the call.
// Returns the HTTP status; `body` receives the JSON.
inline int handle_api_v1(bool is_post, const std::string &route, const JsonValue *json, const ParamGetter &form,
                         const Snapshot &s, const DongleInfo &dongle, const McpConfig &mcp,
                         const HistoryView &history, std::vector<Command> &out, std::string &body) {
  const bool get_route = route.empty() || route == "status" || route == "info" || route == "presets" ||
                         route == "history" || (route == "settings" && !is_post);
  if (get_route) {
    if (is_post) {
      body = v1::error_body("use GET");
      return 405;
    }
    JsonWriter j;
    if (route.empty()) {
      j.begin_object();
      j.key("api_version");
      j.integer(API_VERSION);
      j.key("endpoints");
      j.begin_array();
      for (const char *e : {"GET status", "GET info", "GET presets", "GET settings", "GET history",
                            "POST output", "POST settings", "POST presets/<n>", "POST presets/<n>/recall",
                            "POST remote", "POST clock/sync"})
        j.string(e);
      if (dongle.https_available) {
        j.string("GET certificate");
        j.string("POST certificate");
      }
      j.end_array();
      j.key("mcp");
      j.boolean(mcp.enabled);
      j.end_object();
    } else if (route == "status") {
      v1::write_status(j, s);
    } else if (route == "info") {
      body = v1::render_info(s, dongle, mcp);
      return 200;
    } else if (route == "presets") {
      v1::write_presets(j, s);
    } else if (route == "settings") {
      v1::write_settings(j, s);
    } else {  // history
      if (history.samples == nullptr) {
        body = v1::error_body("history is off on this build");
        return 404;
      }
      body = render_history_request(form, history, s);
      return 200;
    }
    body = j.str();
    return 200;
  }
  if (!is_post) {
    const bool known = route == "output" || route == "remote" || route == "clock/sync" ||
                       route.compare(0, 8, "presets/") == 0;
    body = v1::error_body(known ? "use POST" : "not found");
    return known ? 405 : 404;
  }
  std::string error;
  const int status = v1::write(route, json, json == nullptr ? &form : nullptr, s, out, error);
  body = status == 202 ? "{\"ok\":true}" : v1::error_body(error);
  return status;
}

}  // namespace riden_web
}  // namespace esphome
