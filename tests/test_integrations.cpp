// Host unit tests for the integration interfaces: json_reader.h, riden_api_v1.h, riden_mcp.h.
//   g++ -std=c++17 tests/test_integrations.cpp -o t && ./t
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "../components/riden_web/riden_llms.h"
#include "../components/riden_web/riden_mcp.h"

using namespace esphome;
using namespace esphome::riden_web;

static int failures = 0;
#define CHECK(cond)                                              \
  do {                                                           \
    if (!(cond)) {                                               \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                                \
    }                                                            \
  } while (0)

static bool has(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

static ParamGetter params(std::map<std::string, std::string> m) {
  return [m](const char *name, std::string &value) {
    auto it = m.find(name);
    if (it == m.end())
      return false;
    value = it->second;
    return true;
  };
}

// An RD6030 at 12 V / 1.2 A, output on, preset M1 = 1 V / 2 A / 3 V / 4 A, M2 = 40 V / 2 A.
static riden::Snapshot rd6030() {
  riden::Snapshot s;
  s.online = s.model_detected = true;
  s.model = riden::model_from_id(60301);
  s.update_interval_ms = 250;
  auto set = [&](uint16_t r, uint16_t v) {
    s.regs[r] = v;
    s.valid[r] = true;
  };
  for (uint16_t r = 0; r < 120; r++)
    set(r, 0);
  set(0, 60301);
  set(3, 147);
  set(8, 1200);
  set(9, 150);
  set(10, 1199);
  set(11, 120);
  set(13, 1439);
  set(14, 4810);
  set(18, 1);
  set(69, 1);
  set(72, 4);
  set(82, 6200);
  set(83, 3100);
  for (uint16_t r = 84; r < 88; r++)
    set(r, 100 * (r - 83));
  set(88, 4000);
  set(89, 200);
  set(90, 4200);
  set(91, 300);
  return s;
}

struct Http {
  int status;
  std::string body;
};

static Http v1_call(bool post, const std::string &route, const char *json, const riden::Snapshot &s,
                    std::vector<Command> &cmds, std::map<std::string, std::string> form = {}) {
  JsonValue body;
  std::string error;
  if (json != nullptr && !json_parse(json, body, error)) {
    std::printf("bad test JSON: %s\n", error.c_str());
    failures++;
  }
  DongleInfo info{"riden-test", "2026.11.2", "p", "2.2.0", 60, true, -55};
  McpConfig mcp;
  Http r;
  r.status = handle_api_v1(post, route, json != nullptr ? &body : nullptr, params(form), s, info, mcp,
                           HistoryView{}, cmds, r.body);
  return r;
}

static const char *const META = R"("_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}})";

static McpReply mcp_post(const std::string &body, const McpHeaders &h, const riden::Snapshot &s, std::vector<Command> &cmds,
                    const McpConfig &config, const HistoryView &history = {}) {
  const McpServerInfo server{"riden-dongle", "riden-test", "2.2.0"};
  return mcp_handle(body, h, s, config, server, history, cmds);
}

// A modern (2026-07-28) tools/call with matching headers.
static McpReply call(const char *tool, const std::string &args, const riden::Snapshot &s, std::vector<Command> &cmds,
                     const McpConfig &config, const HistoryView &history = {}) {
  const std::string body = std::string(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":")") + tool +
                           R"(","arguments":)" + args + "," + META + "}}";
  return mcp_post(body, McpHeaders{"2026-07-28", "tools/call", tool}, s, cmds, config, history);
}

static void test_json_reader() {
  JsonValue v;
  std::string e;
  CHECK(json_parse(R"( {"a":[1,-2.5e1,true,null],"b":{"c":"x\"\u00e9\ud83d\ude00"}} )", v, e));
  CHECK(v.is(JsonValue::OBJECT) && v.get("a") != nullptr && v.get("a")->values.size() == 4);
  CHECK(v.get("a")->values[1].number == -25 && v.get("a")->values[1].text == "-25");
  CHECK(v.get("a")->values[2].boolean && v.get("a")->values[3].is(JsonValue::NUL));
  CHECK(v.get("b")->get("c")->text == "x\"\xC3\xA9\xF0\x9F\x98\x80");
  CHECK(v.get("missing") == nullptr);
  // ArduinoJson is lenient about some things (leading zeros, text after the value, unquoted keys);
  // these it refuses.
  for (const char *bad : {"", "{", "{\"a\":}", "[1,]", "\"\\x\"", "tru", "{\"a\"}", "[1 2]", "1e999"}) {
    if (json_parse(bad, v, e)) {
      std::printf("FAIL: parsed %s\n", bad);
      failures++;
    }
  }
  // Depth limit: 10 levels.
  CHECK(json_parse(std::string(10, '[') + std::string(10, ']'), v, e));
  CHECK(!json_parse(std::string(11, '[') + std::string(11, ']'), v, e) && e == "JSON nested too deeply");
  CHECK(!json_parse("", v, e) && e == "empty");
  CHECK(!json_parse("{\"a\":", v, e) && e == "unexpected end of JSON");
  // Integers stay exact (JSON-RPC ids are echoed as sent), large ones too.
  CHECK(json_parse("[9007199254740993,18446744073709551615,0.1]", v, e));
  CHECK(v.values[0].text == "9007199254740993" && v.values[1].text == "18446744073709551615");
  CHECK(std::fabs(v.values[2].number - 0.1) < 1e-7 && v.values[2].text == "0.1");
  // ArduinoJson keeps about 7 significant digits (its parsing isn't always correctly rounded:
  // 59.99 reads as 59.989998). The PSU needs at most 5: values on the PSU's own steps land on the
  // same register value as the exact decimal. (A value exactly halfway between two steps, such as
  // 12.345 V at 0.01 V, may round either way.)
  CHECK(json_parse("[0.01,1.234,6.1234,0.0001,61.2,30.06,0.015,59.99]", v, e));
  const float divs[] = {100, 1000, 10000, 10000, 100, 100, 1000, 100};
  const uint16_t raw[] = {1, 1234, 61234, 1, 6120, 3006, 15, 5999};
  for (size_t k = 0; k < 8; k++) {
    float f = 0;
    CHECK(riden_web::detail::parse_float(v.values[k].text, f) && riden::encode_scaled(f, divs[k]) == raw[k]);
  }
  CHECK(v.values[4].text == "61.2" && v.values[1].text == "1.234");
}

static void test_api_v1() {
  riden::Snapshot s = rd6030();
  std::vector<Command> cmds;

  // The endpoint list names the certificate only where there is HTTPS.
  CHECK(!has(v1_call(false, "", nullptr, s, cmds).body, "certificate"));
  DongleInfo with_https;
  with_https.https_available = true;
  std::string index;
  CHECK(handle_api_v1(false, "", nullptr, params({}), s, with_https, McpConfig{}, HistoryView{}, cmds, index) == 200);
  CHECK(has(index, R"("POST clock/sync","GET certificate","POST certificate"])"));

  Http r = v1_call(false, "status", nullptr, s, cmds);
  CHECK(r.status == 200);
  CHECK(has(r.body, R"("connected":true,"remote_control":true,"model":"RD6030")"));
  CHECK(has(r.body, R"("output":{"enabled":true,"mode":"CV","voltage":11.99,"current":1.20,"power":14.39})"));
  CHECK(has(r.body, R"("setpoint":{"voltage":12.00,"current":1.50})"));
  CHECK(has(r.body, R"("protection":{"ovp":62.00,"ocp":31.00,"tripped":null})"));
  CHECK(has(r.body, R"("input_voltage":48.10)"));

  r = v1_call(false, "info", nullptr, s, cmds);
  CHECK(r.status == 200 && has(r.body, R"("api_version":1)") && has(r.body, R"("firmware":"1.47")"));
  CHECK(has(r.body, R"("limits":{"voltage_max":61.20,"current_max":30.60,"ovp_max":66.00,"ocp_max":33.00)"));
  CHECK(has(r.body, R"("mcp":{"enabled":false)"));

  r = v1_call(false, "presets", nullptr, s, cmds);
  CHECK(has(r.body, R"({"slot":1,"voltage":1.00,"current":2.00,"ovp":3.00,"ocp":4.00})"));
  CHECK(has(r.body, R"({"slot":0,"voltage":0.00,"current":0.00,"ovp":62.00,"ocp":31.00}])"));  // M0, as stored
  r = v1_call(false, "settings", nullptr, s, cmds);
  CHECK(has(r.body, R"("buzzer":true,"backlight":4)"));
  r = v1_call(false, "", nullptr, s, cmds);
  CHECK(r.status == 200 && has(r.body, "\"POST output\""));
  CHECK(v1_call(false, "history", nullptr, s, cmds).status == 404);  // no history in this test
  CHECK(v1_call(false, "nope", nullptr, s, cmds).status == 404);
  CHECK(v1_call(false, "output", nullptr, s, cmds).status == 405);
  CHECK(v1_call(true, "status", nullptr, s, cmds).status == 405);
  CHECK(cmds.empty());

  // Output: setpoints before the output switch.
  r = v1_call(true, "output", R"({"enabled":true,"voltage":5,"current":0.25})", s, cmds);
  CHECK(r.status == 202 && r.body == "{\"ok\":true}");
  CHECK(cmds.size() == 3 && cmds[0].reg == reg::V_SET && cmds[0].values[0] == 500 && cmds[1].reg == reg::I_SET &&
        cmds[1].values[0] == 25 && cmds[2].reg == reg::OUTPUT && cmds[2].values[0] == 1);
  cmds.clear();
  // Form parameters work too.
  r = v1_call(true, "output", nullptr, s, cmds, {{"enabled", "false"}});
  CHECK(r.status == 202 && cmds.size() == 1 && cmds[0].values[0] == 0);
  cmds.clear();

  r = v1_call(true, "output", R"({"voltage":70})", s, cmds);
  CHECK(r.status == 400 && has(r.body, "voltage must be between 0 and 61.20"));
  r = v1_call(true, "output", R"({"volts":5})", s, cmds);
  CHECK(r.status == 400 && has(r.body, "unknown field 'volts'"));
  r = v1_call(true, "output", R"({"voltage":"5"})", s, cmds);
  CHECK(r.status == 400 && has(r.body, "voltage must be a number"));
  r = v1_call(true, "output", R"({"enabled":"yes"})", s, cmds);
  CHECK(r.status == 400 && has(r.body, "enabled must be true or false"));
  r = v1_call(true, "output", "{}", s, cmds);
  CHECK(r.status == 400 && has(r.body, "no field given"));
  r = v1_call(true, "output", "[1]", s, cmds);
  CHECK(r.status == 400 && has(r.body, "JSON object"));
  CHECK(cmds.empty());

  // Settings with v1 names.
  r = v1_call(true, "settings", R"({"boot_logo":false,"backlight":2})", s, cmds);
  CHECK(r.status == 202 && cmds.size() == 2);
  cmds.clear();
  r = v1_call(true, "settings", R"({"backlight":9})", s, cmds);
  CHECK(r.status == 400 && has(r.body, "backlight must be between 0 and 5"));

  // Presets.
  r = v1_call(true, "presets/3", R"({"voltage":5,"current":1,"ovp":6,"ocp":1.5})", s, cmds);
  CHECK(r.status == 202 && cmds.size() == 1 && cmds[0].reg == riden::preset_register(3) && cmds[0].values.size() == 4);
  cmds.clear();
  r = v1_call(true, "presets/3", R"({"voltage":5})", s, cmds);
  CHECK(r.status == 400 && has(r.body, "current must be between"));  // renamed from the UI's "i"
  CHECK(v1_call(true, "presets/10", "{}", s, cmds).status == 404);
  r = v1_call(true, "presets/0", R"({"voltage":5,"current":1,"ovp":6,"ocp":1.5})", s, cmds);
  CHECK(r.status == 404 && has(r.body, "manual setting") && cmds.empty());
  r = v1_call(true, "presets/0/recall", nullptr, s, cmds);
  CHECK(r.status == 202 && cmds.size() == 4 && cmds[1].reg == reg::PRESET && cmds[1].values[0] == 0);
  cmds.clear();
  CHECK(v1_call(true, "presets/x/recall", nullptr, s, cmds).status == 404);
  r = v1_call(true, "presets/2/recall", nullptr, s, cmds);
  CHECK(r.status == 202 && cmds.size() == 1 && cmds[0].reg == reg::PRESET && cmds[0].values[0] == 2);
  cmds.clear();
  CHECK(v1_call(true, "presets/2/recall", R"({"x":1})", s, cmds).status == 400);
  CHECK(v1_call(true, "clock/sync", nullptr, s, cmds).status == 202 && cmds.back().type == Command::SYNC_CLOCK);
  cmds.clear();

  // Remote control off: writes are refused (409) until it is turned back on.
  riden::Snapshot paused = s;
  paused.paused = true;
  paused.online = false;
  r = v1_call(true, "output", R"({"enabled":true})", paused, cmds);
  CHECK(r.status == 409 && has(r.body, "remote control is off"));
  r = v1_call(true, "output", R"({"voltage":99})", paused, cmds);
  CHECK(r.status == 400 && has(r.body, "voltage must be between"));  // invalid beats unavailable
  r = v1_call(true, "remote", R"({"enabled":true})", paused, cmds);
  CHECK(r.status == 202 && cmds.size() == 1 && cmds[0].type == Command::SET_REMOTE && cmds[0].flag);
  cmds.clear();
  riden::Snapshot offline = s;
  offline.online = false;
  CHECK(v1_call(true, "output", R"({"enabled":true})", offline, cmds).status == 409);
  CHECK(has(v1_call(false, "status", nullptr, paused, cmds).body, R"("connected":false,"remote_control":false)"));
}

static void test_mcp_protocol() {
  riden::Snapshot s = rd6030();
  std::vector<Command> cmds;
  McpConfig config;
  config.enabled = true;
  const McpHeaders none;

  // Legacy handshake.
  McpReply r = mcp_post(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"t","version":"1"}}})",
                   none, s, cmds, config);
  CHECK(r.status == 200 && has(r.body, R"("protocolVersion":"2025-06-18")") && has(r.body, R"("tools":{"listChanged":false})"));
  CHECK(has(r.body, R"("serverInfo":{"name":"riden-dongle","title":"riden-test","version":"2.2.0"})"));
  CHECK(has(r.body, "\"instructions\":") && !has(r.body, "resultType"));
  r = mcp_post(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2099-01-01"}})", none, s, cmds,
          config);
  CHECK(has(r.body, R"("protocolVersion":"2025-11-25")"));  // our newest legacy version
  r = mcp_post(R"({"jsonrpc":"2.0","method":"notifications/initialized"})", none, s, cmds, config);
  CHECK(r.status == 202 && r.body.empty());
  r = mcp_post(R"({"jsonrpc":"2.0","id":"p","method":"ping"})", none, s, cmds, config);
  CHECK(r.status == 200 && r.body == R"({"jsonrpc":"2.0","id":"p","result":{}})");
  r = mcp_post(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})", McpHeaders{"2025-06-18", "", ""}, s, cmds, config);
  CHECK(r.status == 200 && has(r.body, R"("name":"get_status")") && has(r.body, R"("name":"set_output")"));
  CHECK(has(r.body, R"("readOnlyHint":false,"destructiveHint":true)") && !has(r.body, "ttlMs"));
  r = mcp_post(R"({"jsonrpc":"2.0","id":3,"method":"resources/list"})", none, s, cmds, config);
  CHECK(r.status == 200 && has(r.body, "-32601"));

  // Framing errors.
  r = mcp_post("{nope", none, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32700") && has(r.body, "\"id\":null"));
  r = mcp_post(R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])", none, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32600"));
  r = mcp_post(R"({"jsonrpc":"1.0","id":1,"method":"ping"})", none, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32600"));
  r = mcp_post(R"({"jsonrpc":"2.0","id":{},"method":"ping"})", none, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32600"));
  r = mcp_post(R"({"jsonrpc":"2.0","id":5,"result":{}})", none, s, cmds, config);
  CHECK(r.status == 202);

  // 2026-07-28.
  const std::string discover = std::string(R"({"jsonrpc":"2.0","id":"d","method":"server/discover","params":{)") + META + "}}";
  r = mcp_post(discover, McpHeaders{"2026-07-28", "server/discover", ""}, s, cmds, config);
  CHECK(r.status == 200 && has(r.body, R"("supportedVersions":["2026-07-28","2025-11-25","2025-06-18","2025-03-26"])"));
  CHECK(has(r.body, R"("resultType":"complete","ttlMs":60000,"cacheScope":"private")"));
  CHECK(has(r.body, R"("io.modelcontextprotocol/serverInfo":{"name":"riden-dongle")"));
  // Header checks.
  r = mcp_post(discover, McpHeaders{"", "server/discover", ""}, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32020"));
  r = mcp_post(discover, McpHeaders{"2026-07-28", "tools/list", ""}, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32020"));
  r = mcp_post(R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2030-01-01","io.modelcontextprotocol/clientCapabilities":{}}}})",
          McpHeaders{"2030-01-01", "tools/list", ""}, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32022") && has(r.body, R"("requested":"2030-01-01")"));
  r = mcp_post(R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})",
          McpHeaders{"2026-07-28", "tools/list", ""}, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32602"));  // clientCapabilities missing
  r = mcp_post(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})", McpHeaders{"2026-07-28", "tools/list", ""}, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32602"));  // header says modern, no _meta
  r = mcp_post(std::string(R"({"jsonrpc":"2.0","id":1,"method":"ping","params":{)") + META + "}}",
          McpHeaders{"2026-07-28", "ping", ""}, s, cmds, config);
  CHECK(r.status == 404 && has(r.body, "-32601"));  // ping is gone in 2026-07-28
  r = call("get_status", "{}", s, cmds, config);
  CHECK(r.status == 200 && has(r.body, R"("isError":false)") && has(r.body, R"("resultType":"complete")"));
  // Mcp-Name must match, also Base64-encoded.
  const std::string body = std::string(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"get_status","arguments":{},)") + META + "}}";
  r = mcp_post(body, McpHeaders{"2026-07-28", "tools/call", "list_presets"}, s, cmds, config);
  CHECK(r.status == 400 && has(r.body, "-32020"));
  r = mcp_post(body, McpHeaders{"2026-07-28", "tools/call", "=?base64?Z2V0X3N0YXR1cw==?="}, s, cmds, config);
  CHECK(r.status == 200 && has(r.body, R"("isError":false)"));
  CHECK(cmds.empty());
}

static void test_mcp_tools() {
  riden::Snapshot s = rd6030();
  std::vector<Command> cmds;
  McpConfig config;
  config.enabled = true;

  McpReply r = call("get_status", "{}", s, cmds, config);
  CHECK(has(r.body, R"("structuredContent":{"status":{"connected":true)"));
  CHECK(has(r.body, R"("limits":{"voltage_max":61.20)") && has(r.body, R"("poll_interval_ms":250)"));

  r = call("set_output", R"({"voltage":5,"current":0.5,"enabled":true})", s, cmds, config);
  CHECK(has(r.body, R"("isError":false)") && has(r.body, "Queued: voltage 5.00 V, current 0.50 A, output on."));
  CHECK(cmds.size() == 3 && cmds[2].reg == reg::OUTPUT);
  cmds.clear();
  // 1 and 0 are taken as true and false, and the reply must say what was really queued.
  r = call("set_output", R"({"enabled":1})", s, cmds, config);
  CHECK(has(r.body, "Queued: output on.") && cmds.size() == 1 && cmds[0].values[0] == 1);
  cmds.clear();
  r = call("set_output", R"({"enabled":0})", s, cmds, config);
  CHECK(has(r.body, "Queued: output off.") && cmds.size() == 1 && cmds[0].values[0] == 0);
  cmds.clear();
  r = call("set_remote_control", R"({"enabled":1})", s, cmds, config);
  CHECK(has(r.body, "Remote control on") && cmds.size() == 1 && cmds[0].flag);
  cmds.clear();
  r = call("set_output", R"({"voltage":5,"ovp":6})", s, cmds, config);
  CHECK(has(r.body, R"("isError":true)") && has(r.body, "unknown argument 'ovp'"));
  r = call("set_output", "{}", s, cmds, config);
  CHECK(has(r.body, R"("isError":true)"));
  r = call("set_output", R"({"voltage":99})", s, cmds, config);
  CHECK(has(r.body, R"("isError":true)") && has(r.body, "voltage must be between 0 and 61.20"));
  r = call("set_protection", R"({"ovp":13,"ocp":2})", s, cmds, config);
  CHECK(has(r.body, R"("isError":false)") && cmds.size() == 2 && cmds[0].reg == reg::OVP);
  cmds.clear();

  r = call("list_presets", "{}", s, cmds, config);
  CHECK(has(r.body, R"({"active":0,"presets":[{"slot":1,"voltage":1.00)"));
  r = call("save_preset", R"({"slot":4,"voltage":3.3,"current":0.1,"ovp":4,"ocp":0.2})", s, cmds, config);
  CHECK(has(r.body, R"("isError":false)") && cmds.size() == 1 && cmds[0].reg == riden::preset_register(4));
  cmds.clear();
  r = call("save_preset", R"({"slot":4,"voltage":3.3})", s, cmds, config);
  CHECK(has(r.body, "missing argument 'current'"));
  r = call("save_preset", R"({"slot":0,"voltage":3.3,"current":0.1,"ovp":4,"ocp":0.2})", s, cmds, config);
  CHECK(has(r.body, R"("isError":true)") && has(r.body, "from 1 to 9") && cmds.empty());
  r = call("recall_preset", R"({"slot":10})", s, cmds, config);
  CHECK(has(r.body, R"("isError":true)") && has(r.body, "from 0 to 9"));
  r = call("recall_preset", R"({"slot":0})", s, cmds, config);
  CHECK(has(r.body, R"("isError":false)") && cmds.size() == 4 && cmds[1].reg == reg::PRESET && cmds[1].values[0] == 0);
  cmds.clear();
  r = call("recall_preset", R"({"slot":2})", s, cmds, config);
  CHECK(has(r.body, R"("isError":false)") && cmds.size() == 1 && cmds[0].values[0] == 2);
  cmds.clear();
  r = call("nope", "{}", s, cmds, config);
  CHECK(has(r.body, "-32602") && has(r.body, "Unknown tool"));

  // Caps: setpoints and presets above them are refused, also a recall of such a preset.
  McpConfig capped = config;
  capped.max_voltage = 24;
  capped.max_current = 3;
  r = call("set_output", R"({"voltage":24.5})", s, cmds, capped);
  CHECK(has(r.body, R"("isError":true)") && has(r.body, "MCP limit of 24 V"));
  r = call("set_output", R"({"current":3.5})", s, cmds, capped);
  CHECK(has(r.body, "MCP limit of 3 A"));
  r = call("save_preset", R"({"slot":5,"voltage":30,"current":1,"ovp":31,"ocp":2})", s, cmds, capped);
  CHECK(has(r.body, R"("isError":true)"));
  r = call("recall_preset", R"({"slot":2})", s, cmds, capped);  // M2 holds 40 V
  CHECK(has(r.body, R"("isError":true)") && has(r.body, "preset 2 has its voltage above"));
  r = call("recall_preset", R"({"slot":1})", s, cmds, capped);
  CHECK(has(r.body, R"("isError":false)"));
  r = call("set_output", R"({"voltage":24,"current":3})", s, cmds, capped);
  CHECK(has(r.body, R"("isError":false)"));
  CHECK(has(call("get_status", "{}", s, cmds, capped).body, R"("limits":{"voltage_max":24.00,"current_max":3.00)"));
  cmds.clear();

  // Read-only: only the reading tools.
  McpConfig ro = config;
  ro.read_only = true;
  r = mcp_post(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})", McpHeaders{}, s, cmds, ro);
  CHECK(has(r.body, "get_status") && has(r.body, "list_presets") && has(r.body, "get_history") &&
        !has(r.body, "set_output") && !has(r.body, "recall_preset") && !has(r.body, "set_remote_control"));
  r = call("set_output", R"({"enabled":true})", s, cmds, ro);
  CHECK(has(r.body, "-32602") && has(r.body, "read-only"));
  CHECK(cmds.empty());

  // Remote control off: status says so, writes ask to take over first.
  riden::Snapshot paused = s;
  paused.paused = true;
  paused.online = false;
  r = call("get_status", "{}", paused, cmds, config);
  CHECK(has(r.body, "Remote control is off"));
  r = call("set_output", R"({"enabled":true})", paused, cmds, config);
  CHECK(has(r.body, R"("isError":true)") && has(r.body, "remote control is off"));
  r = call("set_remote_control", R"({"enabled":true})", paused, cmds, config);
  CHECK(has(r.body, R"("isError":false)") && cmds.size() == 1 && cmds[0].type == Command::SET_REMOTE);
  cmds.clear();

  // History: 20 samples 5 s apart, the last 1 min averaged into 3 rows.
  HistoryBuffer h;
  h.init(100);
  for (uint32_t k = 0; k < 20; k++) {
    HistorySample x{};
    x.t_ms = 5000 * k;
    x.v = uint16_t(1000 + k);
    x.i = 100;
    x.p = 1000;
    x.wh = k;
    x.t_int = 30;
    x.t_ext = HISTORY_NO_TEMP;
    h.push(x);
  }
  AggregateBuffer ag;
  const HistoryView view{&h, 5000, &ag, 300000, 95000};
  r = call("get_history", R"({"minutes":1,"points":3})", s, cmds, config, view);
  CHECK(has(r.body, R"(\"samples\":13)") && has(r.body, R"(\"row_s\":25)"));
  CHECK(has(r.body, R"([0,10.18,1.00,10.00,0.019,0.000,30]]})"));  // the newest row: samples 17..19
  r = call("get_history", R"({"points":500})", s, cmds, config, view);
  CHECK(has(r.body, R"("isError":true)"));
  r = call("get_history", "{}", s, cmds, config);
  CHECK(has(r.body, "history is off"));

  // Long windows come from the aggregates, but only when those reach back further.
  ag.init(4);
  for (uint32_t k = 1; k <= 4; k++) {
    AggregateSample x{};
    x.t_ms = 300000 * k;
    x.v = uint16_t(500 * k);
    x.t_int = 30;
    ag.push(x);
  }
  h.init(100);
  HistorySample recent{};
  recent.t_ms = 1200000;
  recent.v = 2000;
  h.push(recent);
  const HistoryView late{&h, 5000, &ag, 300000, 1260000};
  r = call("get_history", R"({"minutes":1440,"points":4})", s, cmds, config, late);
  CHECK(has(r.body, R"(\"samples\":4)") && has(r.body, R"(\"row_s\":300)") && has(r.body, "[[960,5.00,"));
  r = call("get_history", R"({"minutes":5})", s, cmds, config, late);
  CHECK(has(r.body, R"(\"samples\":1)") && has(r.body, R"(\"row_s\":5)"));
}

// /llms.txt: the llmstxt.org structure, and nothing that leads around the owner's MCP settings.
static void test_llms_txt() {
  const auto has = [](const std::string &t, const char *s) { return t.find(s) != std::string::npos; };
  McpConfig config;
  config.enabled = true;
  std::string t = render_llms_txt(config);
  CHECK(t.compare(0, 2, "# ") == 0 && has(t, "\n\n> "));  // H1, then the summary
  CHECK(t.find("\n# ") == std::string::npos);            // one H1
  // After the first H2 only link lists and short summaries.
  CHECK(t.find("\n### ") < t.find("\n## ") && t.rfind("\n### ") < t.find("\n## "));
  CHECK(has(t, "](api/v1/status)") && has(t, "`/mcp`") && has(t, "POST api/v1/output"));
  CHECK(!has(t, "owner"));
  for (const auto &tool : mcp::TOOLS)
    CHECK(has(t, tool.name));
  for (const char c : t)
    CHECK(static_cast<unsigned char>(c) < 0x80);
  CHECK(t.size() < 4096);

  config.max_voltage = 24, config.max_current = 3;
  t = render_llms_txt(config);
  CHECK(has(t, "at most 24.00 V") && has(t, "at most 3.00 A"));

  config.read_only = true;
  t = render_llms_txt(config);
  CHECK(has(t, "read only") && !has(t, "POST api/") && !has(t, "set_output") && has(t, "](api/v1/status)"));

  t = render_llms_txt(McpConfig{});  // MCP off
  CHECK(!has(t, "MCP server") && !has(t, "/mcp`") && has(t, "POST api/v1/output"));

  // Switches on the page. The owner's limits also hold for the REST API while MCP is off.
  config.enabled = false;
  t = render_llms_txt(config);
  CHECK(has(t, "read only") && !has(t, "POST api/") && !has(t, "/mcp`"));
  McpConfig on;
  on.enabled = true;
  on.max_voltage = 24;
  t = render_llms_txt(on, false);
  CHECK(has(t, "`/mcp`") && has(t, "turned off the REST API") && !has(t, "api/v1/status") && !has(t, "with the REST API too") &&
        has(t, "at most 24.00 V.") && has(t, "\n## "));
  t = render_llms_txt(McpConfig{}, false);
  CHECK(has(t, "turned off both") && !has(t, "/mcp`") && !has(t, "api/v1"));
}

int main() {
  test_json_reader();
  test_api_v1();
  test_mcp_protocol();
  test_mcp_tools();
  test_llms_txt();
  if (failures == 0)
    std::printf("All integration tests passed\n");
  return failures == 0 ? 0 : 1;
}
