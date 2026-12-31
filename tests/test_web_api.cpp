// Host unit tests for riden_web_api.h:
//   g++ -std=c++17 test_web_api.cpp -o t && ./t        (prints the sample state JSON with --dump)
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "../components/riden_web/riden_web_api.h"
#include "../components/riden_web/firmware_image.h"
#include "../components/riden_web/history.h"
#include "../components/riden_web/status_led.h"
#include "../components/riden_web/log_buffer.h"
#include "../components/riden_web/update_server.h"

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

static ParamGetter params(std::map<std::string, std::string> m) {
  return [m](const char *name, std::string &value) {
    auto it = m.find(name);
    if (it == m.end())
      return false;
    value = it->second;
    return true;
  };
}

static riden::Snapshot rd6030() {
  riden::Snapshot s;
  s.online = s.model_detected = true;
  s.model = riden::model_from_id(60301);
  s.address = 1;
  s.baud_rate = 19200;
  auto set = [&](uint16_t r, uint16_t v) {
    s.regs[r] = v;
    s.valid[r] = true;
  };
  for (uint16_t r = 0; r < 42; r++)
    set(r, 0);
  set(0, 60301);
  set(3, 147);
  set(2, 12345);
  set(5, 31);
  set(8, 1200);
  set(10, 1199);
  set(11, 120);
  set(13, 1439);
  set(18, 1);
  set(34, 1);
  set(35, 4);
  for (uint16_t r = 84; r < 88; r++)
    set(r, 100 * (r - 83));  // M1 = 1.00 V, 2.00 A, 3.00 V, 4.00 A
  return s;
}

int main(int argc, char **argv) {
  riden::Snapshot s = rd6030();
  DongleInfo info{"rd6030", "2026.11.2", "", "", 3600, true, -61};
  std::string json = render_state(s, info);
  if (argc > 1 && std::strcmp(argv[1], "--dump") == 0) {
    std::puts(json.c_str());
    return 0;
  }
  CHECK(json.find("\"model\":\"RD6030\"") != std::string::npos);
  CHECK(json.find("\"voltage\":11.99") != std::string::npos);
  CHECK(json.find("\"current\":1.20") != std::string::npos);
  CHECK(json.find("\"power\":14.39") != std::string::npos);
  CHECK(json.find("\"mode\":\"CV\"") != std::string::npos);
  CHECK(json.find("\"temp_ext\":-4") != std::string::npos);
  CHECK(json.find("\"firmware\":\"1.47\"") != std::string::npos);
  CHECK(json.find("\"serial\":\"00012345\"") != std::string::npos);
  CHECK(json.find("[1.00,2.00,3.00,4.00]") != std::string::npos);
  CHECK(json.find("\"presets\":[[1.00,2.00,3.00,4.00],null,") != std::string::npos);
  CHECK(json.find("\"buzzer\":null") != std::string::npos);  // settings not read yet
  CHECK(json.find("\"rssi\":-61") != std::string::npos);
  CHECK(json.find("\"project\":\"\",\"version\":\"\"") != std::string::npos);  // no project set

  // No probe connected: the PSU reports -191 C -> null
  riden::Snapshot np = s;
  np.regs[35] = 191;
  CHECK(render_state(np, info).find("\"temp_ext\":null") != std::string::npos);
  CHECK(riden::temperature_valid(-4) && !riden::temperature_valid(-191));
  // ...and now and then exactly -89 C
  CHECK(!riden::temperature_valid(-89) && riden::temperature_valid(-40));
  np.regs[34] = 1;
  np.regs[35] = 89;
  CHECK(render_state(np, info).find("\"temp_ext\":null") != std::string::npos);

  // JSON string escaping
  JsonWriter j;
  j.begin_object();
  j.key("a");
  j.string("q\"b\\\n");
  j.key("b");
  j.begin_array();
  j.integer(1);
  j.null();
  j.end_array();
  j.end_object();
  CHECK(j.str() == "{\"a\":\"q\\\"b\\\\\\u000a\",\"b\":[1,null]}");

  std::vector<Command> cmds;
  std::string err;

  // Setpoints: scaled and rounded
  CHECK(parse_set(params({{"voltage", "23.45"}, {"current", "1.5"}}), s, cmds, err));
  CHECK(cmds.size() == 2 && cmds[0].reg == 8 && cmds[0].values[0] == 2345 && cmds[1].reg == 9 &&
        cmds[1].values[0] == 150);

  // Range checks (setpoints may go 2 % over the rating: 61.2 V / 30.6 A)
  cmds.clear();
  CHECK(!parse_set(params({{"voltage", "61.5"}}), s, cmds, err) && cmds.empty());
  CHECK(!parse_set(params({{"current", "30.7"}}), s, cmds, err) && cmds.empty());
  CHECK(parse_set(params({{"current", "30.1"}}), s, cmds, err) && cmds.back().values[0] == 3010);
  cmds.clear();
  CHECK(!parse_set(params({{"current", "-1"}}), s, cmds, err));
  CHECK(!parse_set(params({{"current", "abc"}}), s, cmds, err));
  CHECK(!parse_set(params({{"voltage", "nan"}}), s, cmds, err));
  CHECK(parse_set(params({{"ovp", "62"}, {"ocp", "31"}}), s, cmds, err) && cmds.size() == 2);
  // One bad parameter rejects the whole request
  cmds.clear();
  CHECK(!parse_set(params({{"voltage", "5"}, {"backlight", "9"}}), s, cmds, err) && cmds.empty());

  // Flags and ranged values
  cmds.clear();
  CHECK(parse_set(params({{"output", "1"}, {"buzzer", "off"}, {"backlight", "5"}, {"recall", "3"}}), s, cmds, err));
  CHECK(cmds.size() == 4 && cmds[0].reg == 18 && cmds[0].values[0] == 1 && cmds[1].reg == 69 &&
        cmds[1].values[0] == 0);
  CHECK(!parse_set(params({{"output", "2"}}), s, cmds, err));
  {  // Back to M0: the PSU only changes the number, so M0's own values are written too.
    riden::Snapshot m = s;
    auto put = [&](uint16_t r, uint16_t v) { m.regs[r] = v; m.valid[r] = true; };
    put(reg::V_SET, 330);
    put(reg::M0_V, 2468);
    put(reg::M0_I, 500);
    put(reg::OVP, 6200);
    put(reg::OCP, 3020);
    put(reg::TAKE_OUT, 0);
    cmds.clear();
    CHECK(parse_set(params({{"recall", "0"}}), m, cmds, err) && cmds.size() == 4);
    CHECK(cmds[0].reg == reg::OUTPUT && cmds[0].values[0] == 0);  // off first, as at any recall
    CHECK(cmds[1].reg == reg::PRESET && cmds[1].values[0] == 0);
    CHECK(cmds[2].reg == reg::OVP && cmds[2].values == std::vector<uint16_t>({6200, 3020}));
    CHECK(cmds[3].reg == reg::V_SET && cmds[3].values == std::vector<uint16_t>({2468, 500}));
    put(reg::TAKE_OUT, 1);  // keep the output on; falling voltage: setpoints before the limits
    put(reg::V_SET, 3000);
    cmds.clear();
    CHECK(parse_set(params({{"recall", "0"}}), m, cmds, err) && cmds.size() == 3);
    CHECK(cmds[0].reg == reg::PRESET && cmds[1].reg == reg::V_SET && cmds[2].reg == reg::OVP);
    m.valid[reg::M0_V] = false;  // not read yet
    cmds.clear();
    CHECK(!parse_set(params({{"recall", "0"}}), m, cmds, err) && cmds.empty());
  }
  CHECK(!parse_set(params({{"recall", "10"}}), s, cmds, err));
  CHECK(!parse_set(params({{"bogus", "1"}}), s, cmds, err));

  // Offline: refuse
  riden::Snapshot off = s;
  off.online = false;
  cmds.clear();
  CHECK(!parse_set(params({{"output", "1"}}), off, cmds, err) && cmds.empty());

  // Remote control (keypad unlock): no PSU access needed, so allowed while offline
  cmds.clear();
  CHECK(parse_set(params({{"remote", "0"}}), off, cmds, err) && cmds.size() == 1 &&
        cmds[0].type == Command::SET_REMOTE && !cmds[0].flag);
  CHECK(parse_set(params({{"remote", "1"}}), s, cmds, err) && cmds.back().flag);
  CHECK(!parse_set(params({{"remote", "maybe"}}), s, cmds, err));
  CHECK(!parse_set(params({{"remote", "0"}, {"output", "1"}}), off, cmds, err));  // output needs the PSU
  riden::Snapshot ps = s;
  ps.paused = true;
  CHECK(render_state(ps, info).find("\"paused\":true") != std::string::npos);
  CHECK(json.find("\"paused\":false") != std::string::npos);

  // Presets
  cmds.clear();
  CHECK(parse_preset(params({{"n", "2"}, {"v", "5"}, {"i", "1"}, {"ovp", "6"}, {"ocp", "2"}}), s, cmds, err));
  CHECK(cmds.size() == 1 && cmds[0].reg == 88 && cmds[0].values.size() == 4 && cmds[0].values[0] == 500 &&
        cmds[0].values[3] == 200);
  // Factory RD6030 preset values (30.1 A) must save unchanged
  CHECK(parse_preset(params({{"n", "9"}, {"v", "5"}, {"i", "30.1"}, {"ovp", "62"}, {"ocp", "30.2"}}), s, cmds, err));
  CHECK(cmds.back().reg == 116 && cmds.back().values[1] == 3010);
  CHECK(!parse_preset(params({{"n", "0"}, {"v", "5"}, {"i", "1"}, {"ovp", "6"}, {"ocp", "2"}}), s, cmds, err));
  CHECK(!parse_preset(params({{"n", "2"}, {"v", "5"}, {"i", "1"}, {"ovp", "6"}}), s, cmds, err));

  // Link
  cmds.clear();
  CHECK(parse_link(params({{"baud", "115200"}}), s, cmds, err));
  CHECK(cmds.size() == 1 && cmds[0].type == Command::SET_LINK && cmds[0].baud_rate == 115200 && cmds[0].address == 1);
  CHECK(!parse_link(params({{"baud", "12345"}}), s, cmds, err));
  CHECK(!parse_link(params({{"address", "0"}}), s, cmds, err));
  CHECK(!parse_link(params({{"address", "248"}}), s, cmds, err));
  cmds.clear();
  CHECK(parse_link(params({{"reset", "1"}}), off, cmds, err) && cmds[0].type == Command::RESET_LINK);
  // OVP/OCP follow a recalled preset (fw 1.47 doesn't copy its limits into 82/83).
  {
    riden::Snapshot sp = rd6030();
    sp.regs[82] = 6200;
    sp.regs[83] = 3100;
    sp.valid[82] = sp.valid[83] = true;
    CHECK(render_state(sp, info).find("\"ovp\":62.00,\"ocp\":31.00") != std::string::npos);
    cmds.clear();
    CHECK(parse_set(params({{"ovp", "10"}}), sp, cmds, err) && cmds.size() == 1 && cmds[0].reg == 82);
    sp.regs[19] = 1;  // M1 recalled
    CHECK(render_state(sp, info).find("\"ovp\":3.00,\"ocp\":4.00") != std::string::npos);
    cmds.clear();
    CHECK(parse_set(params({{"ovp", "10"}}), sp, cmds, err));
    CHECK(cmds.size() == 2 && cmds[0].reg == 82 && cmds[0].values[0] == 1000 && cmds[1].reg == 86 &&
          cmds[1].values[0] == 1000);
    cmds.clear();
    CHECK(parse_set(params({{"ocp", "5"}}), sp, cmds, err) && cmds.size() == 2 && cmds[0].reg == 83 &&
          cmds[1].reg == 87 && cmds[1].values[0] == 500);
    sp.valid[86] = false;  // preset not read yet: fall back to 82
    CHECK(riden::active_protection_register(sp.regs, sp.valid, false) == 82);
    CHECK(riden::active_protection_register(sp.regs, sp.valid, true) == 87);
    sp.regs[19] = 10;  // out of range
    CHECK(riden::active_protection_register(sp.regs, sp.valid, true) == 83);
  }

  // Home Assistant reporting: allowed values only, works while the PSU is offline.
  cmds.clear();
  CHECK(parse_set(params({{"ha_report", "600"}}), off, cmds, err));
  CHECK(cmds.size() == 1 && cmds[0].type == Command::SET_HA_REPORT && cmds[0].report_s == 600);
  cmds.clear();
  CHECK(parse_set(params({{"ha_report", "0"}}), s, cmds, err) && cmds[0].report_s == 0);
  CHECK(!parse_set(params({{"ha_report", "5"}}), s, cmds, err));
  CHECK(!parse_set(params({{"ha_report", "off"}}), s, cmds, err));
  CHECK(riden::ha_report_index(86400) == 6 && riden::ha_report_index(2) == -1);
  CHECK(render_state(s, info).find("\"ha_report_s\":60,") != std::string::npos);
  // Check while the keypad is released: allowed values only, works while the PSU is offline.
  cmds.clear();
  CHECK(parse_set(params({{"released_check", "60"}}), off, cmds, err));
  CHECK(cmds.size() == 1 && cmds[0].type == Command::SET_RELEASED_CHECK && cmds[0].report_s == 60);
  cmds.clear();
  CHECK(parse_set(params({{"released_check", "0"}}), s, cmds, err) && cmds[0].report_s == 0);
  CHECK(!parse_set(params({{"released_check", "5"}}), s, cmds, err));
  CHECK(!parse_set(params({{"released_check", "1min"}}), s, cmds, err));
  CHECK(riden::released_check_index(600) == 3 && riden::released_check_index(1) == -1);
  CHECK(render_state(s, info).find("\"released_check_s\":0,") != std::string::npos);
  CHECK(render_state(s, info).find("\"not_responding\":false,") != std::string::npos);
  // Poll interval: alone it doesn't touch the link; unchanged address/baud don't reconnect.
  cmds.clear();
  CHECK(parse_link(params({{"interval", "250"}}), s, cmds, err));
  CHECK(cmds.size() == 1 && cmds[0].type == Command::SET_INTERVAL && cmds[0].interval_ms == 250);
  cmds.clear();
  CHECK(parse_link(params({{"address", "1"}, {"baud", std::to_string(s.baud_rate)}, {"interval", "500"}}), s, cmds,
                   err));
  CHECK(cmds.size() == 1 && cmds[0].type == Command::SET_INTERVAL && cmds[0].interval_ms == 500);
  cmds.clear();
  CHECK(parse_link(params({{"baud", "115200"}, {"interval", "200"}}), s, cmds, err));
  CHECK(cmds.size() == 2 && cmds[0].type == Command::SET_LINK && cmds[1].type == Command::SET_INTERVAL);
  CHECK(!parse_link(params({{"interval", "99"}}), s, cmds, err));
  CHECK(!parse_link(params({{"interval", "10001"}}), s, cmds, err));
  CHECK(!parse_link(params({{"interval", "fast"}}), s, cmds, err));

  // RD6006: finer current resolution
  riden::Snapshot s6 = s;
  s6.model = riden::model_from_id(60062);
  cmds.clear();
  CHECK(parse_set(params({{"current", "1.234"}}), s6, cmds, err) && cmds[0].values[0] == 1234);
  CHECK(!parse_set(params({{"current", "7"}}), s6, cmds, err));

  // WiFi
  cmds.clear();
  CHECK(parse_wifi(params({{"ssid", "Lab"}, {"password", "secretpass"}}), true, false, cmds, err));
  CHECK(cmds.size() == 1 && cmds[0].type == Command::SET_WIFI && cmds[0].ssid == "Lab" &&
        cmds[0].password == "secretpass");
  CHECK(parse_wifi(params({{"ssid", "Open"}}), true, false, cmds, err) && cmds.back().password.empty());
  CHECK(!parse_wifi(params({{"ssid", "Lab"}, {"password", "short"}}), true, false, cmds, err));
  CHECK(!parse_wifi(params({{"ssid", ""}}), true, false, cmds, err));
  CHECK(!parse_wifi(params({{"ssid", std::string(33, 'x')}}), true, false, cmds, err));
  CHECK(!parse_wifi(params({{"ssid", "Lab"}}), false, false, cmds, err));
  // Own hotspot password: 8-63 printable characters, not the public setup one; storable without WiFi.
  cmds.clear();
  CHECK(parse_wifi(params({{"ap_password", "my-bench-psu"}}), false, false, cmds, err));
  CHECK(cmds.size() == 1 && cmds[0].type == Command::SET_AP_PASSWORD && cmds[0].password == "my-bench-psu");
  CHECK(parse_wifi(params({{"ap_password", std::string(63, 'x')}}), true, false, cmds, err));
  CHECK(!parse_wifi(params({{"ap_password", "short"}}), true, false, cmds, err) && err.find("8 to 63") != std::string::npos);
  CHECK(!parse_wifi(params({{"ap_password", std::string(64, 'x')}}), true, false, cmds, err));
  CHECK(!parse_wifi(params({{"ap_password", "ridenpsu"}}), true, false, cmds, err) && err.find("public") != std::string::npos);
  CHECK(!parse_wifi(params({{"ap_password", "tab\there"}}), true, false, cmds, err));
  CHECK(!parse_wifi(params({{"ap_password", "caf\xc3\xa9-psu-1"}}), true, false, cmds, err));
  const size_t before = cmds.size();
  CHECK(parse_wifi(params({{"ap_password_reset", "1"}}), false, false, cmds, err));
  CHECK(cmds.size() == before + 1 && cmds.back().type == Command::SET_AP_PASSWORD && cmds.back().password.empty());
  CHECK(!parse_wifi(params({{"ap_password_reset", "0"}}), true, false, cmds, err));
  // The password is the login too (require_password): it can be changed, not removed.
  cmds.clear();
  CHECK(!parse_wifi(params({{"ap_password_reset", "1"}}), true, true, cmds, err) && cmds.empty() &&
        err.find("only be changed") != std::string::npos);
  CHECK(parse_wifi(params({{"ap_password", "my-bench-psu"}}), true, true, cmds, err) && cmds.size() == 1);
  CHECK(riden::hotspot_password_public("", 0) && riden::hotspot_password_public("ridenpsu", 8) &&
        !riden::hotspot_password_public("ridenpsu2", 9));
  DongleInfo winfo{"rd6030", "2026.11.2", "petzah.esp32s3-riden", "1.0.0", 1, true, -50, true, true, false,
                   "Lab \"5G\"", "192.168.1.50"};
  std::string wjson = render_state(s, winfo);
  CHECK(wjson.find("\"project\":\"petzah.esp32s3-riden\",\"version\":\"1.0.0\"") != std::string::npos);
  CHECK(wjson.find("\"wifi\":{\"connected\":true,\"ap\":false,\"ssid\":\"Lab \\\"5G\\\"\",\"ip\":\"192.168.1.50\","
                   "\"static\":false,\"trial_s\":0,\"netmask\":\"\",\"gateway\":\"\",\"dns1\":\"\",\"dns2\":\"\"}") !=
        std::string::npos);
  CHECK(json.find("\"wifi\":null") != std::string::npos);
  winfo.static_ip = true;
  winfo.ip_trial_s = 170;
  winfo.network = {0xC0A80132, 0xFFFFFF00, 0xC0A80101, 0xC0A80101, 0};
  CHECK(render_state(s, winfo).find("\"static\":true,\"trial_s\":170,\"netmask\":\"255.255.255.0\",\"gateway\":\"192.168.1.1\","
                                    "\"dns1\":\"192.168.1.1\",\"dns2\":\"\"}") != std::string::npos);

  // Fixed IP address
  {
    uint32_t ip = 0;
    CHECK(parse_ipv4("192.168.1.50", ip) && ip == 0xC0A80132 && format_ipv4(ip) == "192.168.1.50");
    for (const char *bad : {"", "192.168.1", "192.168.1.", "192.168.1.256", "192.168.1.5.6", "192.168.01.5", " 192.168.1.5",
                            "192.168.1.5 ", "a.b.c.d", "1..2.3", "192.168.1.0005"})
      CHECK(!parse_ipv4(bad, ip));
    const std::map<std::string, std::string> good{{"ip", "192.168.1.50"}, {"netmask", "255.255.255.0"}, {"gateway", "192.168.1.1"}};
    auto with = [&](const char *k, const char *v) {
      auto m = good;
      m[k] = v;
      return params(m);
    };
    cmds.clear();
    CHECK(parse_wifi(params(good), true, true, cmds, err) && cmds.size() == 1 && cmds[0].type == Command::SET_IP && cmds[0].flag &&
          cmds[0].ip.ip == 0xC0A80132 && cmds[0].ip.netmask == 0xFFFFFF00 && cmds[0].ip.gateway == 0xC0A80101 && cmds[0].ip.dns1 == 0);
    CHECK(parse_wifi(with("dns1", "9.9.9.9"), true, true, cmds, err) && cmds.back().ip.dns1 == 0x09090909);
    CHECK(parse_wifi(with("dns2", ""), true, true, cmds, err) && cmds.back().ip.dns2 == 0);
    CHECK(parse_wifi(with("netmask", "255.255.0.0"), true, true, cmds, err));
    cmds.clear();
    for (const auto &bad : {std::pair<const char *, const char *>{"ip", "192.168.1.0"}, {"ip", "192.168.1.255"}, {"ip", "192.168.2.50"},
                            {"ip", "192.168.1.1"}, {"ip", "127.0.0.1"}, {"ip", "x"}, {"netmask", "255.0.255.0"},
                            {"netmask", "255.255.255.255"}, {"netmask", "0.0.0.0"}, {"netmask", ""}, {"gateway", "10.0.0.1"},
                            {"gateway", ""}, {"dns1", "nas"}, {"dns1", "255.255.255.255"}, {"dns2", "0.1.2.3"}}) {
      err.clear();
      CHECK(!parse_wifi(with(bad.first, bad.second), true, true, cmds, err) && cmds.empty() && !err.empty());
    }
    CHECK(!parse_wifi(params(good), false, true, cmds, err));  // no WiFi in this build
    CHECK(parse_wifi(params({{"dhcp", "1"}}), true, true, cmds, err) && cmds.back().type == Command::SET_IP && !cmds.back().flag);
    CHECK(!parse_wifi(params({{"dhcp", "0"}}), true, true, cmds, err));

    const IpSettings a{0xC0A80132, 0xFFFFFF00, 0xC0A80101}, b{0xC0A80133, 0xFFFFFF00, 0xC0A80101};
    StaticIp st;
    CHECK(st.joined("Lab") == nullptr && !st.on("Lab") && !st.expired(IP_TRIAL_MS * 2) && !st.reached());
    st.start_trial(a, "Lab", 1000);
    CHECK(!st.reached());  // the request came to the old address, before the dongle reconnected
    CHECK(st.joined("Other") == nullptr && !st.reached());
    CHECK(st.joined("Lab") != nullptr && st.joined("Lab")->ip == a.ip && st.on("Lab") && !st.on("Other"));
    CHECK(st.trial_left_s(1000) == 180 && st.trial_left_s(180500) == 1 && st.trial_left_s(181000) == 0);
    CHECK(st.stored().on == 0);  // a restart now ends the trial
    CHECK(st.reached() && !st.reached() && !st.trial() && st.stored().on == 1 && !strcmp(st.stored().ssid, "Lab"));
    CHECK(st.joined("Lab")->ip == a.ip && st.joined("Other") == nullptr);
    st.start_trial(b, "Lab", 0xFFFFFF00u);  // the clock wraps around during this one
    CHECK(st.joined("Lab")->ip == b.ip && !st.expired(0xFFFFFF00u + IP_TRIAL_MS - 1) && st.expired(0xFFFFFF00u + IP_TRIAL_MS));
    CHECK(!st.expired(0xFFFFFF00u + IP_TRIAL_MS + 1) && st.joined("Lab")->ip == a.ip);  // back to the one before
    StaticIp restarted;
    restarted.load(st.stored());
    CHECK(restarted.joined("Lab")->ip == a.ip && !restarted.trial());
    st.use_dhcp();
    CHECK(st.joined("Lab") == nullptr && st.stored().on == 0);
  }

  // REST API and MCP switches
  cmds.clear();
  CHECK(parse_set(params({{"rest_api", "0"}, {"mcp", "1"}, {"mcp_read_only", "1"}, {"mcp_max_voltage", "24"}, {"mcp_max_current", ""}}),
                  riden::Snapshot{}, cmds, err) && cmds.size() == 5);  // without a PSU too
  CHECK(cmds[0].type == Command::SET_REST_API && !cmds[0].flag && cmds[1].type == Command::SET_MCP && cmds[1].flag);
  CHECK(cmds[2].type == Command::SET_MCP_READ_ONLY && cmds[2].flag && cmds[3].type == Command::SET_MCP_VOLTAGE && cmds[3].limit == 24);
  CHECK(cmds[4].type == Command::SET_MCP_CURRENT && cmds[4].limit == 0);
  cmds.clear();
  for (const char *bad : {"0", "-1", "nan", "inf", "24V", "1001"})
    CHECK(!parse_set(params({{"mcp_max_voltage", bad}}), s, cmds, err) && cmds.empty());
  CHECK(!parse_set(params({{"rest_api", "maybe"}}), s, cmds, err) && err == "rest_api must be 0 or 1");
  CHECK(json.find("\"services\":{\"rest_api\":true,\"mcp\":null}}") != std::string::npos);
  {
    const McpConfig mcp{true, false, 24, 0};
    DongleInfo d;
    d.rest_api = false;
    d.mcp = &mcp;
    CHECK(render_state(s, d).find("\"services\":{\"rest_api\":false,\"mcp\":{\"enabled\":true,\"read_only\":false,"
                                  "\"max_voltage\":24.000,\"max_current\":null}}}") != std::string::npos);
  }

  // History ring buffer (dongle RAM)
  {
    HistoryBuffer h;
    h.init(3);
    CHECK(h.size() == 0 && h.index_after(0) == 0);
    auto sample = [](uint32_t t, uint16_t v) {
      HistorySample x{};
      x.t_ms = t;
      x.v = v;
      x.t_ext = HISTORY_NO_TEMP;
      return x;
    };
    for (uint32_t k = 1; k <= 5; k++)
      h.push(sample(k * 1000, uint16_t(k * 100)));  // seq 1..5, keeps 3..5
    CHECK(h.size() == 3 && h.total() == 5 && h.first_seq() == 3);
    CHECK(h.at(0).v == 300 && h.at(2).v == 500);
    CHECK(h.index_after(0) == 0 && h.index_after(3) == 1 && h.index_after(5) == 3 && h.index_after(9) == 3);

    HistoryBucket b;
    CHECK(b.empty());
    b.add(1200, 100, 1200, 6200);
    b.add(1200, 300, 3600, 6100);
    HistorySample avg = b.take(7000, 1500, 18000, 31, HISTORY_NO_TEMP);
    CHECK(b.empty() && avg.v == 1200 && avg.i == 200 && avg.p == 2400 && avg.vin == 6150 && avg.ah == 1500);
    CHECK(history_temperature(0, 31) == 31 && history_temperature(1, 89) == HISTORY_NO_TEMP);

    riden::Snapshot hs = rd6030();
    hs.regs[14] = 0;
    h.init(4);
    avg.t_ms = 1000;
    h.push(avg);
    avg.t_ms = 6000;
    avg.t_ext = -4;
    h.push(avg);
    std::string hj = render_history(h, hs, 11000, 5000, 0, 1);
    CHECK(hj.find("\"step_s\":5,\"size\":2,\"next\":1,\"more\":true") != std::string::npos);
    CHECK(hj.find("[[10.0,12.00,2.00,24.00,18.000,1.500,31,null,61.50]]") != std::string::npos);
    hj = render_history(h, hs, 11000, 5000, 1, 0);
    CHECK(hj.find("\"next\":2,\"more\":false,\"samples\":[[5.0,") != std::string::npos);
    CHECK(hj.find(",31,-4,61.50]]") != std::string::npos);
    hj = render_history(h, hs, 11000, 5000, 2, 0);  // nothing newer
    CHECK(hj.find("\"next\":2,\"more\":false,\"samples\":[]") != std::string::npos);
    hs.model_detected = false;  // can't decode yet
    CHECK(render_history(h, hs, 11000, 5000, 0, 0).find("\"samples\":[]") != std::string::npos);
    // Aggregates: the averages plus the lowest and highest readings of the interval.
    hs.model_detected = true;
    b.add(500, 10, 50, 6200);
    b.add(1500, 50, 750, 6000);
    b.add(1000, 30, 400, 6100);
    AggregateBuffer ag;
    ag.init(2);
    ag.push(b.take(1000, 1500, 18000, 31, HISTORY_NO_TEMP));
    b.add(700, 20, 140, 6300);  // nothing left over from the interval before
    ag.push(b.take(301000, 1500, 18000, 31, HISTORY_NO_TEMP));
    const HistoryView view{&h, 5000, &ag, 300000, 301000};
    hj = render_history_request(params({{"aggregate", "1"}}), view, hs);
    CHECK(hj.find("\"step_s\":300,\"size\":2,\"next\":2,\"more\":false") != std::string::npos);
    CHECK(hj.find("[[300.0,10.00,0.30,4.00,18.000,1.500,31,null,61.00,5.00,15.00,0.10,0.50,0.50,7.50,60.00,62.00],") !=
          std::string::npos);
    CHECK(hj.find(",63.00,7.00,7.00,0.20,0.20,1.40,1.40,63.00,63.00]]") != std::string::npos);
    hj = render_history_request(params({{"aggregate", "1"}, {"after", "1"}}), view, hs);
    CHECK(hj.find("\"samples\":[[0.0,7.00,") != std::string::npos);
    CHECK(render_history_request(params({}), view, hs).find("\"step_s\":5,") != std::string::npos);
    // Samples from before the last wrap of millis() must not come back as new ones.
    CHECK(!ag.oldest_expired(1000 + HISTORY_MAX_AGE_MS) && ag.oldest_expired(1001 + HISTORY_MAX_AGE_MS));
    ag.pop_oldest();
    CHECK(ag.size() == 1 && ag.at(0).t_ms == 301000 && ag.first_seq() == 2 && ag.index_after(1) == 0);

    h.init(0);  // history off
    h.push(avg);
    CHECK(h.size() == 0);
  }

  // Firmware updates and Home Assistant pairing.
  {
    using riden_web::detail::version_newer;
    CHECK(version_newer("2.0.3", "2.0.2") && !version_newer("2.0.2", "2.0.3") && !version_newer("2.0.2", "2.0.2"));
    CHECK(version_newer("2.0.10", "2.0.9") && version_newer("10.0.0", "9.9.9") && !version_newer("1.10.0", "2.0.0"));
    CHECK(version_newer("2.1", "2.0.9") && version_newer("2.0.1", "2.0") && !version_newer("2.0", "2.0.0"));
    CHECK(version_newer("0.0.1-test", "0.0.0-test") && !version_newer("", "1.0.0") && version_newer("1.0.0", ""));

    // After a failed check: again after 5 min, 15 min and 1 h, then no more until a check has worked.
    constexpr uint32_t MIN = 60000;
    for (uint32_t t0 : {0U, 0xFFFFFFFFU - 7 * MIN}) {  // the second one: over millis()' overflow
      UpdateRetry retry;
      CHECK(!retry.poll(false, t0) && !retry.poll(true, t0) && !retry.poll(true, t0 + 5 * MIN - 1));
      CHECK(retry.poll(true, t0 + 5 * MIN) && !retry.poll(true, t0 + 5 * MIN + 1000));
      CHECK(!retry.poll(true, t0 + 20 * MIN - 1) && retry.poll(true, t0 + 20 * MIN));
      CHECK(!retry.poll(true, t0 + 80 * MIN - 1) && retry.poll(true, t0 + 80 * MIN));
      CHECK(!retry.poll(true, t0 + 500 * MIN));
      CHECK(!retry.poll(false, t0 + 501 * MIN) && !retry.poll(true, t0 + 502 * MIN));
      CHECK(!retry.poll(true, t0 + 506 * MIN) && retry.poll(true, t0 + 507 * MIN));
    }

    // The checks a dongle makes by itself: once connected, every 6 h, and after a failed one in turns at GitHub and
    // the update server.
    for (uint32_t t0 : {1000U, 0xFFFFFFFFU - 400 * MIN}) {
      UpdateSchedule s;
      UpdateCheck k{};
      s.configure(360 * MIN);
      CHECK(!s.poll(false, false, t0, k) && !s.poll(false, false, t0 + MIN, k));  // no network yet
      uint32_t t = t0 + 2 * MIN;
      CHECK(!s.poll(true, false, t, k) && !s.poll(true, false, t + 9999, k) && s.poll(true, false, t + 10000, k));
      CHECK(k.reason == CheckReason::START && !k.direct);
      t += 10000;
      CHECK(!s.poll(true, false, t + 1, k) && !s.poll(true, false, t + 360 * MIN - 1, k) && s.poll(true, false, t + 360 * MIN, k));
      CHECK(k.reason == CheckReason::TIMER && !k.direct);
      t += 360 * MIN;
      CHECK(!s.poll(true, true, t + 1000, k) && s.poll(true, true, t + 1000 + 5 * MIN, k));
      CHECK(k.reason == CheckReason::RETRY && k.direct);
      CHECK(!s.poll(true, true, t + 1000 + 20 * MIN - 1, k) && s.poll(true, true, t + 1000 + 20 * MIN, k));
      CHECK(k.reason == CheckReason::RETRY && !k.direct);
      CHECK(s.poll(true, true, t + 1000 + 80 * MIN, k) && k.direct);
      CHECK(!s.poll(true, true, t + 300 * MIN, k) && s.poll(true, true, t + 360 * MIN, k) && k.reason == CheckReason::TIMER);
      // Off: nothing by itself, also no retry; the button asks GitHub.
      CHECK(s.is_automatic() && !s.button().direct && s.button().reason == CheckReason::BUTTON);
      s.set_automatic(false);
      CHECK(!s.poll(true, false, t + 900 * MIN, k) && !s.poll(true, true, t + 2000 * MIN, k) && s.button().direct);
      s.set_automatic(true);
      CHECK(s.poll(true, false, t + 2001 * MIN, k) && k.reason == CheckReason::TIMER);
    }
    {
      UpdateSchedule s;  // no regular checks configured
      UpdateCheck k{};
      CHECK(!s.poll(true, false, 1000, k) && !s.poll(true, false, 900 * MIN, k));
    }
    {
      UpdateReport r;
      r.from = "2.8.0";
      r.board = "xiao-c6";
      r.model = "RD6030";
      r.psu_version = "1.47";
      const std::string server = "https://riden.znik.uk";
      CHECK(update_check_url(server, r, CheckReason::TIMER) ==
            "https://riden.znik.uk/v1/manifest?from=2.8.0&board=xiao-c6&model=RD6030&psu=1.47&why=timer");
      r.signal = signal_level(-70);
      r.memory = memory_level(39999);
      r.ha = "yes";
      r.reset = "power";
      r.result = "ok";
      r.from = "2.8.0 &x=\"";  // can't break the address
      CHECK(update_check_url(server, r, CheckReason::START) ==
            "https://riden.znik.uk/v1/manifest?from=2.8.0__x__&board=xiao-c6&model=RD6030&psu=1.47&why=start&signal=fair"
            "&mem=low&ha=yes&reset=power&update=ok");
      CHECK(!strcmp(signal_level(-67), "good") && !strcmp(signal_level(-76), "poor"));
      CHECK(!strcmp(memory_level(40000), "ok") && !strcmp(memory_level(19999), "critical"));
      CHECK(on_update_server(server, "https://riden.znik.uk/v1/firmware/x") && !on_update_server(server, "https://riden.znik.uk.evil/x"));
      CHECK(!on_update_server(server, "https://riden.znik.uk/other") && !on_update_server(server, "https://github.com/x") && !on_update_server(server, "") && !on_update_server("", "/x"));
      StoredInstall i;
      CHECK(!strcmp(install_result(i, "2.8.0"), ""));
      i.state = StoredInstall::STARTED;
      strcpy(i.target, "2.8.1");
      CHECK(!strcmp(install_result(i, "2.8.1"), "ok") && !strcmp(install_result(i, "2.8.0"), "failed"));
      i.state = StoredInstall::FAILED;
      CHECK(!strcmp(install_result(i, "2.8.1"), "failed"));
      std::vector<Command> ac;
      std::string aerr;
      CHECK(parse_set(params({{"auto_check", "0"}}), riden::Snapshot{}, ac, aerr));  // needs no PSU
      CHECK(ac.size() == 1 && ac[0].type == Command::SET_AUTO_CHECK && !ac[0].flag);
      CHECK(!parse_set(params({{"auto_check", "off?"}}), riden::Snapshot{}, ac, aerr));
    }

    FirmwareInfo fw;
    std::vector<Command> fc;
    std::string ferr;
    CHECK(parse_firmware(params({{"check", "1"}}), fw, fc, ferr) == 409);  // no update source
    fw.updates = true;
    fw.current = "1.10.0";
    CHECK(parse_firmware(params({{"check", "1"}}), fw, fc, ferr) == 200);
    CHECK(fc.size() == 1 && fc[0].type == Command::FW_CHECK);
    fc.clear();
    CHECK(parse_firmware(params({{"install", "1"}}), fw, fc, ferr) == 409 && fc.empty());  // nothing known
    fw.state = FirmwareInfo::NONE;
    CHECK(parse_firmware(params({{"install", "1"}}), fw, fc, ferr) == 409);
    fw.state = FirmwareInfo::AVAILABLE;
    fw.latest = "1.11.0";
    CHECK(parse_firmware(params({{"install", "1"}}), fw, fc, ferr) == 200);
    CHECK(fc.size() == 1 && fc[0].type == Command::FW_INSTALL);
    fc.clear();
    CHECK(parse_firmware(params({{"install", "0"}}), fw, fc, ferr) == 400);
    CHECK(parse_firmware(params({{"install", "yes"}}), fw, fc, ferr) == 400);
    CHECK(parse_firmware(params({{"reboot", "1"}}), fw, fc, ferr) == 400);
    fw.state = FirmwareInfo::INSTALLING;
    CHECK(parse_firmware(params({{"install", "1"}}), fw, fc, ferr) == 409);
    CHECK(parse_firmware(params({{"check", "1"}}), fw, fc, ferr) == 409 && fc.empty());

    // An uploaded file is judged by its first bytes.
    {
      uint8_t head[IMAGE_HEAD_SIZE] = {0xE9};
      head[12] = 9;  // ESP32-S3
      memcpy(head + 32, "\x32\x54\xCD\xAB", 4);
      strcpy(reinterpret_cast<char *>(head) + 48, "2.4.6");
      auto check = [&](const char *current, bool refuse_older = true, uint16_t chip = 9) {
        return check_image_head(head, chip, current, refuse_older);
      };
      auto has = [](const std::string &text, const char *part) { return text.find(part) != std::string::npos; };
      CHECK(check("2.4.6").empty() && check("2.4.5").empty());
      CHECK(has(check("2.4.10"), "version 2.4.6 is older than the installed 2.4.10"));
      CHECK(check("2.4.10", false).empty());
      CHECK(has(check("2.4.6", true, 13), "for ESP32-S3, but this dongle has an ESP32-C6"));
      memset(head + 48, 0x01, 32);  // no end, not printable: must stay within the field
      CHECK(has(check("2.4.6"), "version ???"));
      head[32] = 0x50;
      CHECK(has(check("2.4.6"), "factory image"));
      head[0] = 'P';
      CHECK(has(check("2.4.6"), "not a firmware image"));
      memset(head, 0xFF, sizeof(head));  // ESP32-C5 factory image
      CHECK(has(check("2.4.6"), "factory image"));
    }

    // JSON: defaults (no update source, no encryption)
    std::string js = render_state(s, info);
    CHECK(js.find("\"firmware\":{\"updates\":false,\"state\":\"unknown\",\"progress\":null,") != std::string::npos);
    CHECK(js.find("\"latest\":null") != std::string::npos);
    CHECK(js.find("\"check_failed\":false,\"automatic\":true,\"upload\":false}") != std::string::npos);
    CHECK(js.find("\"uptime\":3600,\"boot\":0,") != std::string::npos);
    CHECK(js.find("\"temperature\":null,") != std::string::npos);  // no sensor on this board
    CHECK(js.find("\"memory\":null,\"led\":null}") != std::string::npos);  // not known, as on the host build
    CHECK(json.find("\"board\":null") != std::string::npos);
    DongleInfo named = info;
    named.board = "XIAO ESP32C6";
    named.temperature = -4.04f;
    CHECK(render_state(s, named, FirmwareInfo{}).find("\"temperature\":-4.0,") != std::string::npos);
    CHECK(render_state(s, named, FirmwareInfo{}).find("\"board\":\"XIAO ESP32C6\"") != std::string::npos);
    // HTTPS: null without it (as on the host build); no fingerprint until the authority is made
    CHECK(js.find("\"https\":null,") != std::string::npos);
    named.https_available = true;
    CHECK(render_state(s, named, FirmwareInfo{}).find(
              "\"https\":{\"running\":false,\"http_enabled\":true,\"ca_sha256\":null,\"endorsed\":false},") !=
          std::string::npos);
    named.https_running = named.https_endorsed = true;
    named.http = false;
    named.https_fingerprint = "AB:CD";
    CHECK(render_state(s, named, FirmwareInfo{}).find(
              "\"https\":{\"running\":true,\"http_enabled\":false,\"ca_sha256\":\"AB:CD\",\"endorsed\":true},") !=
          std::string::npos);
    // Status LED: (wifi, hotspot, own hotspot password, remote control, PSU online, not responding)
    CHECK(status_led(true, false, false, true, true, false) == StatusLed::ACTIVE);
    CHECK(render_state(s, named, FirmwareInfo{}).find("\"led\":null}") != std::string::npos);
    named.led = status_led_name(StatusLed::ACTIVE);
    named.led_swapped = true;
    CHECK(render_state(s, named, FirmwareInfo{}).find("\"led\":{\"shows\":\"green, blinking\",\"swapped\":true}}") !=
          std::string::npos);
    std::vector<Command> lc;
    std::string lerr;
    CHECK(parse_set(params({{"led_swap", "1"}}), riden::Snapshot{}, lc, lerr));  // needs no PSU
    CHECK(lc.size() == 1 && lc[0].type == Command::SET_LED_SWAP && lc[0].flag);
    CHECK(!parse_set(params({{"led_swap", "2"}}), riden::Snapshot{}, lc, lerr));
    CHECK(status_led(true, false, false, true, false, false) == StatusLed::NO_PSU);
    CHECK(status_led(true, false, false, false, false, false) == StatusLed::RELEASED);  // not asked: not blamed
    CHECK(status_led(true, false, false, false, false, true) == StatusLed::NO_PSU);
    CHECK(status_led(false, false, false, true, true, false) == StatusLed::CONNECTING);  // WiFi first, PSU or not
    CHECK(status_led(false, true, false, false, true, false) == StatusLed::NO_NETWORK);
    CHECK(status_led(false, false, true, false, true, false) == StatusLed::CONNECTING);
    CHECK(status_led(false, true, true, true, true, false) == StatusLed::ACTIVE);  // the own hotspot is a network
    CHECK(status_led(false, true, true, true, false, true) == StatusLed::NO_PSU);

    // Chip and flash: as esptool shows them.
    HardwareInfo hw;
    CHECK(chip_summary(hw).empty() && flash_summary(hw).empty());
    JsonWriter none;
    none.begin_object();
    write_hardware(none, hw);
    none.end_object();
    CHECK(none.str() == "{\"chip\":null,\"flash\":null,\"psram\":null}");
    hw.chip = "ESP32-S3 (QFN56)";
    hw.revision = "v0.2";
    hw.features = {"Wi-Fi", "BT 5 (LE)"};
    hw.cores = 2;
    hw.cpu_mhz = 240;
    hw.crystal_mhz = 40;
    hw.flash_size = 4 << 20;
    hw.flash_id = 0x464016;
    hw.flash_embedded = true;
    hw.flash_mode = "DIO";
    hw.flash_mhz = 80;
    hw.psram_size = 2 << 20;
    hw.psram_vendor = "AP_3v3";
    CHECK(chip_summary(hw) == "ESP32-S3 (QFN56) v0.2" && flash_summary(hw) == "4 MB XMC (embedded)");
    JsonWriter full;
    full.begin_object();
    write_hardware(full, hw);
    full.end_object();
    CHECK(full.str() ==
          "{\"chip\":{\"name\":\"ESP32-S3 (QFN56)\",\"revision\":\"v0.2\",\"cores\":2,\"cpu_mhz\":240,"
          "\"crystal_mhz\":40,\"features\":[\"Wi-Fi\",\"BT 5 (LE)\"]},"
          "\"flash\":{\"size\":4194304,\"manufacturer\":\"XMC\",\"manufacturer_id\":\"46\",\"device_id\":\"4016\","
          "\"embedded\":true,\"mode\":\"DIO\",\"mhz\":80},\"psram\":{\"size\":2097152,\"vendor\":\"AP_3v3\"}}");
    hw.flash_id = 0x010005;  // an unknown maker, small numbers keep their zeros
    hw.flash_embedded = false;
    CHECK(flash_summary(hw) == "4 MB (external)");
    JsonWriter odd;
    odd.begin_object();
    write_hardware(odd, hw);
    odd.end_object();
    CHECK(odd.str().find("\"manufacturer\":\"\",\"manufacturer_id\":\"01\",\"device_id\":\"0005\"") != std::string::npos);
    DongleInfo mem = info;
    mem.heap_total = 300000, mem.heap_free = 150000, mem.heap_min_free = 120000, mem.heap_largest_block = 90000;
    CHECK(render_state(s, mem).find("\"memory\":{\"total\":300000,\"free\":150000,\"min_free\":120000,"
                                    "\"largest_block\":90000},") != std::string::npos);
    CHECK(js.find("\"ha\":{\"encryption\":false,\"paired\":false,\"pairing\":null}") != std::string::npos);
    // available, then installing with progress; paired
    fw.state = FirmwareInfo::AVAILABLE;
    fw.release_url = "https://example.invalid/r";
    fw.encryption = true;
    fw.ha_paired = true;
    js = render_state(s, info, fw);
    CHECK(js.find("\"state\":\"available\",\"progress\":null,\"current\":\"1.10.0\",\"latest\":\"1.11.0\"") !=
          std::string::npos);
    CHECK(js.find("\"ha\":{\"encryption\":true,\"paired\":true,\"pairing\":null}") != std::string::npos);
    fw.check_failed = true;
    CHECK(render_state(s, info, fw).find("\"check_failed\":true,") != std::string::npos);
    fw.check_failed = false;
    fw.state = FirmwareInfo::INSTALLING;
    fw.has_progress = true;
    fw.progress = 42.4f;
    js = render_state(s, info, fw);
    CHECK(js.find("\"state\":\"installing\",\"progress\":42,") != std::string::npos);
  }

  // Home Assistant number limits per model.
  {
    using riden::NumberKind;
    using riden::number_limits;
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    const auto rd6030 = riden::model_from_id(60301);
    CHECK(near(number_limits(rd6030, NumberKind::VOLTAGE_SETPOINT).max, 61.2f) &&
          near(number_limits(rd6030, NumberKind::VOLTAGE_SETPOINT).step, 0.01f));
    CHECK(near(number_limits(rd6030, NumberKind::CURRENT_SETPOINT).max, 30.6f) &&
          near(number_limits(rd6030, NumberKind::OCP).max, 33.0f) && near(number_limits(rd6030, NumberKind::OVP).max, 66.0f));
    const auto rd6006 = riden::model_from_id(60062);
    CHECK(near(number_limits(rd6006, NumberKind::CURRENT_SETPOINT).max, 6.12f) &&
          near(number_limits(rd6006, NumberKind::CURRENT_SETPOINT).step, 0.001f) &&
          near(number_limits(rd6006, NumberKind::VOLTAGE_SETPOINT).step, 0.01f));
    const auto rd6006p = riden::model_from_id(60065);
    CHECK(near(number_limits(rd6006p, NumberKind::CURRENT_SETPOINT).step, 0.0001f) &&
          near(number_limits(rd6006p, NumberKind::VOLTAGE_SETPOINT).step, 0.001f));
    const auto rd6012p = riden::model_from_id(60125);
    CHECK(near(number_limits(rd6012p, NumberKind::CURRENT_SETPOINT).max, 12.24f) &&
          near(number_limits(rd6012p, NumberKind::CURRENT_SETPOINT).step, 0.001f));
    const auto unknown = riden::model_from_id(12345);
    CHECK(!unknown.known && near(number_limits(unknown, NumberKind::CURRENT_SETPOINT).max, 30.6f));
  }

  {
    // Log buffer: colour codes and line ends dropped, paged, oldest lines dropped past the size limit.
    LogBuffer logs;
    const char colored[] = "\x1b[0;36m[D][riden:123]: Hello \"psu\"\x1b[0m\n";
    logs.push(5, colored, sizeof(colored) - 1);
    std::string r = logs.render(0);
    CHECK(r == "{\"next\":1,\"more\":false,\"lines\":[[1,5,\"[D][riden:123]: Hello \\\"psu\\\"\"]]}");
    CHECK(logs.render(1) == "{\"next\":1,\"more\":false,\"lines\":[]}");
    std::string longline(1000, 'x');
    logs.push(3, longline.c_str(), longline.size());
    CHECK(logs.render(1).find(std::string(LOG_LINE_MAX, 'x') + "\"") != std::string::npos);  // cut at LOG_LINE_MAX
    for (int k = 0; k < 400; k++)
      logs.push(3, "[I][x:1]: line of filler text, about fifty bytes long", 50);
    CHECK(logs.bytes() <= LOG_BUFFER_BYTES && logs.size() < 402);
    r = logs.render(0);
    CHECK(r.find("\"more\":true") != std::string::npos);  // pages of LOG_PAGE_MAX lines
    CHECK(r.find("[1,5,") == std::string::npos);            // the oldest lines are gone
    CHECK(logs.render(100000).find("\"next\":402") != std::string::npos);  // a seq from before a restart
  }

  {
    // Passwords don't get into the log: what ESPHome conceals, and the hotspot's password.
    LogBuffer logs;
    auto line = [&](const std::string &text, const char *secret) {
      const std::string seq = std::to_string(logs.size());
      logs.push(3, text.c_str(), text.size(), secret);
      const std::string r = logs.render(uint32_t(std::stoul(seq)));
      const size_t from = r.find(",3,\"") + 4;
      return r.substr(from, r.find("\"]", from) - from);
    };
    CHECK(line("\x1b[0;32m[I]  Password=\x1b[8m'wifi-pass'\x1b[28m, more\x1b[0m", "") == "[I]  Password=***, more");
    CHECK(line("\x1b[8m'cut off", "") == "***");
    CHECK(line("a \x1b[8msecret\x1b[0m b", "") == "a *** b");
    CHECK(line("  AP Password: 'bench-psu-42'", "bench-psu-42") == "  AP Password: '***'");
    CHECK(line("bench-psu-42bench-psu-42", "bench-psu-42") == "******");
    CHECK(line(std::string(LOG_LINE_MAX - 5, 'x') + "bench-psu-42", "bench-psu-42").find("bench") == std::string::npos);
    CHECK(line("AP Password: 'ridenpsu'", "") == "AP Password: 'ridenpsu'");
  }

  if (failures == 0)
    std::printf("All web API tests passed\n");
  return failures == 0 ? 0 : 1;
}
