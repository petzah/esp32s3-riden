// MCP (Model Context Protocol) server for AI assistants, on the dongle itself: Streamable
// HTTP at <path>/mcp, one JSON response per POST (no SSE streams, no sessions).
// Framework-independent; host unit-testable.
//
// Dual-era: protocol 2026-07-28 (stateless; version, capabilities and identity in each
// request's _meta, server/discover, mirrored Mcp-Method / Mcp-Name headers) and the
// handshake-based 2025-03-26 / 2025-06-18 / 2025-11-25 (initialize, ping).
//
// The tools reuse the REST API v1 requests (riden_api_v1.h), so the same validation applies,
// plus optional caps on voltage/current and a read-only mode (McpConfig).
#pragma once

#include <cstring>
#include <string>
#include <vector>

#include "history.h"
#include "json_reader.h"
#include "riden_api_v1.h"
#include "riden_web_api.h"

namespace esphome {
namespace riden_web {

static const char *const MCP_MODERN_VERSION = "2026-07-28";
static const char *const MCP_LEGACY_VERSIONS[] = {"2025-11-25", "2025-06-18", "2025-03-26"};
static const char *const MCP_META_VERSION = "io.modelcontextprotocol/protocolVersion";
static const char *const MCP_META_CAPABILITIES = "io.modelcontextprotocol/clientCapabilities";
static const uint32_t MCP_CACHE_TTL_MS = 60000;  // read-only mode changes the tools, and is a setting on the page

// JSON-RPC and MCP error codes.
static const int RPC_PARSE_ERROR = -32700;
static const int RPC_INVALID_REQUEST = -32600;
static const int RPC_METHOD_NOT_FOUND = -32601;
static const int RPC_INVALID_PARAMS = -32602;
static const int MCP_HEADER_MISMATCH = -32020;
static const int MCP_UNSUPPORTED_VERSION = -32022;

// The HTTP request headers MCP looks at ("" when absent).
struct McpHeaders {
  std::string protocol_version;  // MCP-Protocol-Version
  std::string method;            // Mcp-Method
  std::string name;              // Mcp-Name
};

struct McpServerInfo {
  const char *name;     // e.g. "riden-dongle"
  const char *title;    // the dongle's name, e.g. "riden-a1b2c3"
  const char *version;  // firmware release
};

struct McpReply {
  int status{200};
  std::string body;  // empty for 202 Accepted
};

static const char *const MCP_INSTRUCTIONS =
    "Controls a Riden RD60xx bench power supply through its WiFi dongle. Units: V, A, W, Ah, Wh, degrees C.\n"
    "- Call get_status first. If remote_control is false, the dongle has released the PSU's front panel and is "
    "not talking to it: ask the user before taking over with set_remote_control(enabled=true), which locks the "
    "PSU keypad.\n"
    "- The output powers real hardware. Before turning it on, agree the voltage and the current limit with the "
    "user, set them with set_output, then enable the output. Prefer a low current limit.\n"
    "- Changes are applied on the dongle's next poll of the PSU: confirm them with get_status.\n"
    "- mode CV or CC says which limit is regulating; OVP or OCP means a protection tripped and the output is off.\n"
    "- The dongle may cap voltage and current below the PSU's rating: see limits in get_status.";

namespace mcp {

struct Tool {
  const char *name;
  const char *title;
  const char *description;
  const char *input_schema;  // JSON
  bool read_only;
  bool idempotent;
};

// In a fixed order (clients may cache the list).
static const Tool TOOLS[] = {
    {"get_status", "Get PSU status",
     "Live readings and state of the power supply: output on/off, regulation mode (CV, CC, or OVP/OCP when a "
     "protection tripped), measured voltage/current/power, setpoints, protection limits, input voltage, "
     "temperatures, charge and energy counters, and the accepted ranges (limits).",
     R"({"type":"object","properties":{},"additionalProperties":false})", true, true},
    {"set_output", "Set output",
     "Set the output voltage and/or current limit, and/or switch the output on or off. Setpoints are written "
     "before the output is switched, so one call can set the values and turn it on.",
     R"({"type":"object","properties":{"voltage":{"type":"number","minimum":0,"description":"Output voltage setpoint, V"},"current":{"type":"number","minimum":0,"description":"Current limit, A"},"enabled":{"type":"boolean","description":"true turns the output on, false off"}},"additionalProperties":false})",
     false, true},
    {"set_protection", "Set protection limits",
     "Set the over-voltage (OVP) and/or over-current (OCP) protection thresholds. When one is exceeded the PSU "
     "switches the output off.",
     R"({"type":"object","properties":{"ovp":{"type":"number","minimum":0,"description":"Over-voltage protection, V"},"ocp":{"type":"number","minimum":0,"description":"Over-current protection, A"}},"additionalProperties":false})",
     false, true},
    {"list_presets", "List presets", "The stored presets M1 to M9 (voltage, current, OVP, OCP), M0 (slot 0, the manual setting the PSU "
     "starts with) and the active one.",
     R"({"type":"object","properties":{},"additionalProperties":false})", true, true},
    {"save_preset", "Save preset", "Store voltage, current, OVP and OCP in preset slot 1 to 9.",
     R"({"type":"object","properties":{"slot":{"type":"integer","minimum":1,"maximum":9},"voltage":{"type":"number","minimum":0},"current":{"type":"number","minimum":0},"ovp":{"type":"number","minimum":0},"ocp":{"type":"number","minimum":0}},"required":["slot","voltage","current","ovp","ocp"],"additionalProperties":false})",
     false, true},
    {"recall_preset", "Recall preset",
     "Make preset slot 1 to 9 active, or go back to the manual setting M0 (slot 0): its voltage, current, OVP "
     "and OCP take effect at once.",
     R"({"type":"object","properties":{"slot":{"type":"integer","minimum":0,"maximum":9}},"required":["slot"],"additionalProperties":false})",
     false, true},
    {"get_history", "Get measurement history",
     "Recent output voltage, current and power (averaged), energy, charge and internal temperature, from the "
     "dongle's RAM history (lost when it restarts; gaps while the PSU was not polled): fine for the last 2 hours, "
     "5 minute averages for up to 24 hours. Oldest row first.",
     R"({"type":"object","properties":{"minutes":{"type":"number","minimum":1,"maximum":1440,"description":"How far back, default 10"},"points":{"type":"integer","minimum":1,"maximum":120,"description":"Rows at most, default 30"}},"additionalProperties":false})",
     true, true},
    {"set_remote_control", "Set remote control",
     "true: the dongle polls and controls the PSU (its keypad is locked). false: the dongle stops talking to the "
     "PSU so its front panel can be used; the other tools then cannot read or change it.",
     R"({"type":"object","properties":{"enabled":{"type":"boolean"}},"required":["enabled"],"additionalProperties":false})",
     false, true},
};

struct Context {
  const Snapshot &snap;
  const McpConfig &config;
  const McpServerInfo &server;
  const HistoryView &history;  // locked by the caller
};

struct ToolResult {
  bool error{false};
  std::string text;
  std::string structured;  // JSON, or empty
};

inline ToolResult tool_error(const std::string &message) { return {true, message, ""}; }

inline bool listed(const Tool &t, const McpConfig &c) { return t.read_only || !c.read_only; }

inline const Tool *find_tool(const std::string &name, const McpConfig &c) {
  for (const auto &t : TOOLS) {
    if (name == t.name && listed(t, c))
      return &t;
  }
  return nullptr;
}

// Checks the arguments against the tool's schema properties (names, required, types are
// checked by the API layer). Returns an error message or "".
inline std::string check_arguments(const JsonValue &args, const Tool &tool) {
  JsonValue schema;
  std::string error;
  json_parse(tool.input_schema, schema, error);
  const JsonValue *props = schema.get("properties");
  for (const auto &key : args.keys) {
    if (props == nullptr || props->get(key.c_str()) == nullptr) {
      std::string allowed;
      if (props != nullptr) {
        for (const auto &k : props->keys)
          allowed += (allowed.empty() ? "" : ", ") + k;
      }
      return "unknown argument '" + key + "'" + (allowed.empty() ? " (this tool takes none)" : " (expected " + allowed + ")");
    }
  }
  const JsonValue *required = schema.get("required");
  if (required != nullptr) {
    for (const auto &r : required->values) {
      if (args.get(r.text.c_str()) == nullptr)
        return "missing argument '" + r.text + "'";
    }
  }
  return "";
}

inline std::string fmt_value(float v, int decimals, const char *unit) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%.*f %s", decimals, v, unit);
  return buf;
}

// "voltage 5.00 V" style summary of what was queued.
inline std::string describe(const JsonValue &args, const Snapshot &s) {
  const int vd = riden::decimals_for(s.model.v_div);
  const int id = riden::decimals_for(s.current_div());
  std::string out;
  auto add = [&out](const std::string &part) { out += (out.empty() ? "" : ", ") + part; };
  for (size_t k = 0; k < args.keys.size(); k++) {
    const std::string &key = args.keys[k];
    const JsonValue &v = args.values[k];
    if (key == "voltage" || key == "ovp") {
      add(key + " " + fmt_value(float(v.number), vd, "V"));
    } else if (key == "current" || key == "ocp") {
      add(key + " " + fmt_value(float(v.number), id, "A"));
    } else if (key == "enabled") {
      add(v1::json_true(&v) ? "output on" : "output off");
    }
  }
  return out;
}

inline std::string applied_note(const Snapshot &s) {
  return " The PSU applies it on the dongle's next poll (every " + std::to_string(s.update_interval_ms) +
         " ms); confirm with get_status.";
}

// Refuses setpoints above the configured caps. Returns an error message or "".
inline std::string check_caps(const JsonValue &args, const McpConfig &c) {
  const JsonValue *v = args.get("voltage");
  const JsonValue *i = args.get("current");
  char buf[96];
  if (c.max_voltage > 0 && v != nullptr && v->is(JsonValue::NUMBER) && v->number > c.max_voltage + 1e-6) {
    snprintf(buf, sizeof(buf), "voltage above the dongle's MCP limit of %.3g V", c.max_voltage);
    return buf;
  }
  if (c.max_current > 0 && i != nullptr && i->is(JsonValue::NUMBER) && i->number > c.max_current + 1e-6) {
    snprintf(buf, sizeof(buf), "current above the dongle's MCP limit of %.3g A", c.max_current);
    return buf;
  }
  return "";
}

// A copy of `args` without `drop`.
inline JsonValue without(const JsonValue &args, const char *drop) {
  JsonValue out;
  out.type = JsonValue::OBJECT;
  for (size_t k = 0; k < args.keys.size(); k++) {
    if (args.keys[k] != drop) {
      out.keys.push_back(args.keys[k]);
      out.values.push_back(args.values[k]);
    }
  }
  return out;
}

inline bool slot_argument(const JsonValue &args, uint32_t lowest, uint32_t &slot) {
  const JsonValue *v = args.get("slot");
  if (v == nullptr || !v->is(JsonValue::NUMBER) || v->number != double(long(v->number)) || v->number < lowest ||
      v->number > riden::NUM_PRESETS)
    return false;
  slot = uint32_t(v->number);
  return true;
}

inline ToolResult write_result(int status, const std::string &error, const std::string &what, const Snapshot &s) {
  if (status != 202)
    return tool_error(error);
  return {false, "Queued: " + what + "." + applied_note(s), "{\"ok\":true}"};
}

inline ToolResult status_tool(const Context &c) {
  const Snapshot &s = c.snap;
  JsonWriter j;
  j.begin_object();
  j.key("status");
  v1::write_status(j, s);
  j.key("limits");
  v1::write_limits(j, s, output_limits(s, c.config.max_voltage, c.config.max_current));
  j.key("poll_interval_ms");
  j.integer(s.update_interval_ms);
  j.end_object();
  std::string note;
  if (s.paused) {
    note = "Remote control is off: the dongle is not talking to the PSU (front-panel use). Values are the last "
           "ones read. set_remote_control(enabled=true) takes over (ask the user first).\n";
  } else if (!s.online) {
    note = "The PSU is not answering: its values are null until it does.\n";
  }
  return {false, note + j.str(), j.str()};
}

inline ToolResult presets_tool(const Context &c) {
  JsonWriter j;
  j.begin_object();
  detail::raw(j, c.snap, "active", reg::PRESET);
  j.key("presets");
  v1::write_presets(j, c.snap);
  j.end_object();
  return {false, j.str(), j.str()};
}

// Averages the samples of the last `minutes` into at most `points` rows.
template<typename Ring>
inline ToolResult history_rows(const Context &c, const Ring &h, uint32_t step_ms, double minutes, long points) {
  const Snapshot &s = c.snap;
  const uint32_t now_ms = c.history.now_ms;
  const double window_ms = minutes * 60000.0;
  size_t first = h.size();
  for (size_t k = 0; k < h.size(); k++) {
    if (double(now_ms - h.at(k).t_ms) <= window_ms) {
      first = k;
      break;
    }
  }
  const size_t count = s.model_detected ? h.size() - first : 0;
  const size_t per_row = count == 0 ? 1 : (count + size_t(points) - 1) / size_t(points);
  const ModelInfo &mi = s.model;
  const float i_div = s.current_div();
  const int vd = riden::decimals_for(mi.v_div), id = riden::decimals_for(i_div), pd = riden::decimals_for(mi.p_div);

  JsonWriter j;
  j.begin_object();
  j.key("samples");
  j.integer((long long) count);
  j.key("row_s");
  j.number(per_row * step_ms / 1000.0, 0);
  j.key("columns");
  j.begin_array();
  for (const char *col : {"age_s", "voltage", "current", "power", "energy_wh", "charge_ah", "temperature"})
    j.string(col);
  j.end_array();
  j.key("rows");
  j.begin_array();
  for (size_t start = first; count != 0 && start < h.size(); start += per_row) {
    const size_t end = std::min(h.size(), start + per_row);
    double v = 0, i = 0, pw = 0;
    for (size_t k = start; k < end; k++) {
      v += h.at(k).v;
      i += h.at(k).i;
      pw += h.at(k).p;
    }
    const double n = double(end - start);
    const HistorySample &last = h.at(end - 1);
    j.begin_array();
    j.number((now_ms - last.t_ms) / 1000.0, 0);
    j.number(v / n / mi.v_div, vd);
    j.number(i / n / i_div, id);
    j.number(pw / n / mi.p_div, pd);
    j.number(last.wh / 1000.0, 3);
    j.number(last.ah / 1000.0, 3);
    if (last.t_int == HISTORY_NO_TEMP) {
      j.null();
    } else {
      j.integer(last.t_int);
    }
    j.end_array();
  }
  j.end_array();
  j.end_object();
  std::string text = j.str();
  if (count == 0)
    text = "No history in that window (the dongle records only while it polls the PSU).\n" + text;
  return {false, text, j.str()};
}

inline ToolResult history_tool(const Context &c, const JsonValue &args) {
  double minutes = 10;
  long points = 30;
  const JsonValue *m = args.get("minutes");
  const JsonValue *p = args.get("points");
  if (m != nullptr) {
    if (!m->is(JsonValue::NUMBER) || m->number < 1 || m->number > 1440)
      return tool_error("minutes must be a number from 1 to 1440");
    minutes = m->number;
  }
  if (p != nullptr) {
    if (!p->is(JsonValue::NUMBER) || p->number != double(long(p->number)) || p->number < 1 || p->number > 120)
      return tool_error("points must be a whole number from 1 to 120");
    points = long(p->number);
  }
  const HistoryView &h = c.history;
  if (h.samples == nullptr)
    return tool_error("the history is off on this dongle");
  // The aggregates only where the fine samples don't reach back far enough and they do.
  const HistoryBuffer &fine = *h.samples;
  const AggregateBuffer &coarse = *h.aggregates;
  const uint32_t fine_age = fine.size() != 0 ? h.now_ms - fine.at(0).t_ms : 0;
  if (minutes * 60000.0 > double(fine_age) + h.aggregate_step_ms && coarse.size() != 0 && h.now_ms - coarse.at(0).t_ms > fine_age)
    return history_rows(c, coarse, h.aggregate_step_ms, minutes, points);
  return history_rows(c, fine, h.step_ms, minutes, points);
}

inline ToolResult call_tool(const Tool &tool, const JsonValue &args, const Context &c, std::vector<Command> &out) {
  const std::string problem = check_arguments(args, tool);
  if (!problem.empty())
    return tool_error(problem);
  const Snapshot &s = c.snap;
  const std::string name = tool.name;
  std::string error;
  if (name == "get_status")
    return status_tool(c);
  if (name == "list_presets")
    return presets_tool(c);
  if (name == "get_history")
    return history_tool(c, args);
  if (name == "set_output" || name == "set_protection") {
    if (args.keys.empty())
      return tool_error(name == "set_output" ? "give voltage, current and/or enabled" : "give ovp and/or ocp");
    const std::string capped = check_caps(args, c.config);
    if (!capped.empty())
      return tool_error(capped);
    const int status = v1::write("output", &args, nullptr, s, out, error);
    return write_result(status, error, describe(args, s), s);
  }
  if (name == "set_remote_control") {
    const int status = v1::write("remote", &args, nullptr, s, out, error);
    const bool on = v1::json_true(args.get("enabled"));
    if (status != 202)
      return tool_error(error);
    return {false,
            on ? "Remote control on: the dongle takes over the PSU (keypad locked). Readings arrive within a "
                 "few seconds; check with get_status."
               : "Remote control off: the dongle stops polling; the PSU keypad unlocks in a few seconds.",
            "{\"ok\":true}"};
  }
  uint32_t slot;
  const uint32_t lowest = name == "recall_preset" ? 0 : 1;  // M0 is the manual setting: not for saving
  if (!slot_argument(args, lowest, slot))
    return tool_error("slot must be a whole number from " + std::to_string(lowest) + " to 9");
  const std::string route = "presets/" + std::to_string(slot);
  if (name == "save_preset") {
    const std::string capped = check_caps(args, c.config);
    if (!capped.empty())
      return tool_error(capped);
    const JsonValue values = without(args, "slot");
    const int status = v1::write(route, &values, nullptr, s, out, error);
    return write_result(status, error, "preset " + std::to_string(slot) + ": " + describe(values, s), s);
  }
  // recall_preset: with caps set, the stored values must be known and within them.
  if (c.config.max_voltage > 0 || c.config.max_current > 0) {
    const uint16_t base = riden::preset_register(uint8_t(slot));
    if (!s.model_detected || !detail::has(s, base) || !detail::has(s, base + 1))
      return tool_error("preset " + std::to_string(slot) + " has not been read yet; try again in a few seconds");
    JsonValue stored;
    stored.type = JsonValue::OBJECT;
    JsonValue v, i;
    v.type = i.type = JsonValue::NUMBER;
    v.number = s.regs[base] / s.model.v_div;
    i.number = s.regs[base + 1] / s.current_div();
    stored.keys = {"voltage", "current"};
    stored.values = {v, i};
    const std::string capped = check_caps(stored, c.config);
    if (!capped.empty())
      return tool_error("preset " + std::to_string(slot) + " has its " + capped);
  }
  const int status = v1::write(route + "/recall", nullptr, nullptr, s, out, error);
  return write_result(status, error, "recall of preset " + std::to_string(slot), s);
}

// ---------------------------------------------------------------------------
// JSON-RPC framing
// ---------------------------------------------------------------------------
inline void write_id(JsonWriter &j, const JsonValue *id) {
  j.key("id");
  if (id == nullptr || id->is(JsonValue::NUL)) {
    j.null();
  } else if (id->is(JsonValue::NUMBER)) {
    j.raw_json(id->text);
  } else {
    j.string(id->text.c_str());
  }
}

inline McpReply error_reply(int http_status, const JsonValue *id, int code, const std::string &message,
                            const std::string &data_json = "") {
  JsonWriter j;
  j.begin_object();
  j.key("jsonrpc");
  j.string("2.0");
  write_id(j, id);
  j.key("error");
  j.begin_object();
  j.key("code");
  j.integer(code);
  j.key("message");
  j.string(message.c_str());
  if (!data_json.empty()) {
    j.key("data");
    j.raw_json(data_json);
  }
  j.end_object();
  j.end_object();
  return {http_status, j.str()};
}

// Starts {"jsonrpc":"2.0","id":…,"result":{ ; finish() closes it, adding the 2026-07-28 fields.
class ResultWriter {
 public:
  ResultWriter(const JsonValue *id) {
    this->j.begin_object();
    this->j.key("jsonrpc");
    this->j.string("2.0");
    write_id(this->j, id);
    this->j.key("result");
    this->j.begin_object();
  }
  McpReply finish(bool modern, const McpServerInfo &server, bool cacheable) {
    if (modern) {
      this->j.key("resultType");
      this->j.string("complete");
      if (cacheable) {
        this->j.key("ttlMs");
        this->j.integer(MCP_CACHE_TTL_MS);
        this->j.key("cacheScope");
        this->j.string("private");
      }
      this->j.key("_meta");
      this->j.begin_object();
      this->j.key("io.modelcontextprotocol/serverInfo");
      write_server_info(this->j, server);
      this->j.end_object();
    }
    this->j.end_object();
    this->j.end_object();
    return {200, this->j.str()};
  }
  static void write_server_info(JsonWriter &j, const McpServerInfo &server) {
    j.begin_object();
    j.key("name");
    j.string(server.name);
    j.key("title");
    j.string(server.title);
    j.key("version");
    j.string(server.version);
    j.end_object();
  }
  JsonWriter j;
};

inline void write_capabilities(JsonWriter &j) {
  j.begin_object();
  j.key("tools");
  j.begin_object();
  j.key("listChanged");
  j.boolean(false);
  j.end_object();
  j.end_object();
}

inline std::string supported_versions_json() {
  JsonWriter j;
  j.begin_array();
  j.string(MCP_MODERN_VERSION);
  for (const char *v : MCP_LEGACY_VERSIONS)
    j.string(v);
  j.end_array();
  return j.str();
}

inline bool is_legacy_version(const std::string &v) {
  for (const char *x : MCP_LEGACY_VERSIONS) {
    if (v == x)
      return true;
  }
  return false;
}

inline bool base64_decode(const std::string &in, std::string &out) {
  int bits = 0;
  uint32_t acc = 0;
  out.clear();
  for (char c : in) {
    int v;
    if (c >= 'A' && c <= 'Z') {
      v = c - 'A';
    } else if (c >= 'a' && c <= 'z') {
      v = c - 'a' + 26;
    } else if (c >= '0' && c <= '9') {
      v = c - '0' + 52;
    } else if (c == '+') {
      v = 62;
    } else if (c == '/') {
      v = 63;
    } else if (c == '=') {
      break;
    } else {
      return false;
    }
    acc = (acc << 6) | uint32_t(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out += char((acc >> bits) & 0xFF);
    }
  }
  return true;
}

// Mcp-Name header value: plain, or "=?base64?…?=".
inline std::string header_value(const std::string &raw) {
  static const char PREFIX[] = "=?base64?";
  if (raw.size() >= sizeof(PREFIX) + 1 && raw.compare(0, sizeof(PREFIX) - 1, PREFIX) == 0 &&
      raw.compare(raw.size() - 2, 2, "?=") == 0) {
    std::string out;
    if (base64_decode(raw.substr(sizeof(PREFIX) - 1, raw.size() - sizeof(PREFIX) - 1), out))
      return out;
  }
  return raw;
}

}  // namespace mcp

// Handles one POST to the MCP endpoint.
inline McpReply mcp_handle(const std::string &body, const McpHeaders &headers, const Snapshot &snap,
                           const McpConfig &config, const McpServerInfo &server, const HistoryView &history,
                           std::vector<Command> &out) {
  using namespace mcp;
  JsonValue msg;
  std::string error;
  if (!json_parse(body, msg, error))
    return error_reply(400, nullptr, RPC_PARSE_ERROR, "Parse error: " + error);
  if (!msg.is(JsonValue::OBJECT))
    return error_reply(400, nullptr, RPC_INVALID_REQUEST, "Invalid Request: send one JSON-RPC object (no batches)");
  const JsonValue *jsonrpc = msg.get("jsonrpc");
  const JsonValue *id = msg.get("id");
  const JsonValue *method_value = msg.get("method");
  if (id != nullptr && !id->is(JsonValue::NUMBER) && !id->is(JsonValue::STRING))
    return error_reply(400, nullptr, RPC_INVALID_REQUEST, "Invalid Request: id must be a string or a number");
  if (jsonrpc == nullptr || !jsonrpc->is(JsonValue::STRING) || jsonrpc->text != "2.0")
    return error_reply(400, id, RPC_INVALID_REQUEST, "Invalid Request: jsonrpc must be \"2.0\"");
  if (method_value == nullptr) {
    // A response to a request of ours: we never send any.
    return {202, ""};
  }
  if (!method_value->is(JsonValue::STRING))
    return error_reply(400, id, RPC_INVALID_REQUEST, "Invalid Request: method must be a string");
  const std::string &method = method_value->text;
  if (id == nullptr)
    return {202, ""};  // a notification (e.g. notifications/initialized): nothing to do

  static const JsonValue EMPTY_OBJECT = [] {
    JsonValue v;
    v.type = JsonValue::OBJECT;
    return v;
  }();
  const JsonValue *params = msg.get("params");
  if (params != nullptr && !params->is(JsonValue::OBJECT))
    return error_reply(400, id, RPC_INVALID_PARAMS, "Invalid params: params must be an object");
  if (params == nullptr)
    params = &EMPTY_OBJECT;
  const JsonValue *meta = params->get("_meta");
  const JsonValue *meta_version = meta != nullptr ? meta->get(MCP_META_VERSION) : nullptr;

  // --- 2025-xx clients: initialize handshake, then plain requests ---------------------------
  const bool modern = meta_version != nullptr && method != "initialize";
  if (!modern) {
    if (headers.protocol_version == MCP_MODERN_VERSION)
      return error_reply(400, id, RPC_INVALID_PARAMS,
                         std::string("Invalid params: _meta.") + MCP_META_VERSION + " is required");
    if (method == "initialize") {
      const JsonValue *requested = params->get("protocolVersion");
      std::string version = MCP_LEGACY_VERSIONS[0];
      if (requested != nullptr && requested->is(JsonValue::STRING) && is_legacy_version(requested->text))
        version = requested->text;
      ResultWriter r(id);
      r.j.key("protocolVersion");
      r.j.string(version.c_str());
      r.j.key("capabilities");
      write_capabilities(r.j);
      r.j.key("serverInfo");
      ResultWriter::write_server_info(r.j, server);
      r.j.key("instructions");
      r.j.string(MCP_INSTRUCTIONS);
      return r.finish(false, server, false);
    }
    if (method == "ping") {
      ResultWriter r(id);
      return r.finish(false, server, false);
    }
  } else {
    // --- 2026-07-28: every request stands alone ---------------------------------------------
    const std::string requested = meta_version->is(JsonValue::STRING) ? meta_version->text : "";
    if (headers.protocol_version.empty() || headers.protocol_version != requested)
      return error_reply(400, id, MCP_HEADER_MISMATCH,
                         "Header mismatch: MCP-Protocol-Version header '" + headers.protocol_version +
                             "' does not match the body's '" + requested + "'");
    if (requested != MCP_MODERN_VERSION) {
      JsonWriter data;
      data.begin_object();
      data.key("supported");
      data.raw_json(supported_versions_json());
      data.key("requested");
      data.string(requested.c_str());
      data.end_object();
      return error_reply(400, id, MCP_UNSUPPORTED_VERSION, "Unsupported protocol version", data.str());
    }
    if (meta->get(MCP_META_CAPABILITIES) == nullptr)
      return error_reply(400, id, RPC_INVALID_PARAMS,
                         std::string("Invalid params: _meta.") + MCP_META_CAPABILITIES + " is required");
    if (headers.method != method)
      return error_reply(400, id, MCP_HEADER_MISMATCH,
                         "Header mismatch: Mcp-Method header '" + headers.method + "' does not match '" + method + "'");
    if (method == "tools/call") {
      const JsonValue *name = params->get("name");
      const std::string body_name = name != nullptr && name->is(JsonValue::STRING) ? name->text : "";
      if (header_value(headers.name) != body_name)
        return error_reply(400, id, MCP_HEADER_MISMATCH,
                           "Header mismatch: Mcp-Name header does not match the tool name '" + body_name + "'");
    }
  }

  if (method == "server/discover") {
    ResultWriter r(id);
    r.j.key("supportedVersions");
    r.j.raw_json(supported_versions_json());
    r.j.key("capabilities");
    write_capabilities(r.j);
    r.j.key("instructions");
    r.j.string(MCP_INSTRUCTIONS);
    return r.finish(modern, server, true);
  }
  if (method == "tools/list") {
    ResultWriter r(id);
    r.j.key("tools");
    r.j.begin_array();
    for (const auto &t : TOOLS) {
      if (!listed(t, config))
        continue;
      r.j.begin_object();
      r.j.key("name");
      r.j.string(t.name);
      r.j.key("title");
      r.j.string(t.title);
      r.j.key("description");
      r.j.string(t.description);
      r.j.key("inputSchema");
      r.j.raw_json(t.input_schema);
      r.j.key("annotations");
      r.j.begin_object();
      r.j.key("title");
      r.j.string(t.title);
      r.j.key("readOnlyHint");
      r.j.boolean(t.read_only);
      if (!t.read_only) {
        r.j.key("destructiveHint");
        r.j.boolean(true);
        r.j.key("idempotentHint");
        r.j.boolean(t.idempotent);
      }
      r.j.key("openWorldHint");
      r.j.boolean(false);
      r.j.end_object();
      r.j.end_object();
    }
    r.j.end_array();
    return r.finish(modern, server, true);
  }
  if (method == "tools/call") {
    const JsonValue *name = params->get("name");
    const JsonValue *args = params->get("arguments");
    if (name == nullptr || !name->is(JsonValue::STRING))
      return error_reply(200, id, RPC_INVALID_PARAMS, "Invalid params: name must be a string");
    const Tool *tool = find_tool(name->text, config);
    if (tool == nullptr)
      return error_reply(200, id, RPC_INVALID_PARAMS,
                         "Unknown tool: " + name->text + (config.read_only ? " (the dongle's MCP is read-only)" : ""));
    if (args != nullptr && !args->is(JsonValue::OBJECT))
      return error_reply(200, id, RPC_INVALID_PARAMS, "Invalid params: arguments must be an object");
    const Context ctx{snap, config, server, history};
    const ToolResult result = call_tool(*tool, args != nullptr ? *args : EMPTY_OBJECT, ctx, out);
    ResultWriter r(id);
    r.j.key("content");
    r.j.begin_array();
    r.j.begin_object();
    r.j.key("type");
    r.j.string("text");
    r.j.key("text");
    r.j.string(result.text.c_str());
    r.j.end_object();
    r.j.end_array();
    if (!result.structured.empty()) {
      r.j.key("structuredContent");
      r.j.raw_json(result.structured);
    }
    r.j.key("isError");
    r.j.boolean(result.error);
    return r.finish(modern, server, false);
  }
  return error_reply(modern ? 404 : 200, id, RPC_METHOD_NOT_FOUND, "Method not found: " + method);
}

}  // namespace riden_web
}  // namespace esphome
