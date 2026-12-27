// Host unit tests for riden_protocol.h:  g++ -std=c++17 -I../components/riden test_protocol.cpp && ./a.out
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

#include "riden_protocol.h"

using namespace esphome::riden;

static int failures = 0;
#define CHECK(cond)                                              \
  do {                                                           \
    if (!(cond)) {                                               \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                                \
    }                                                            \
  } while (0)

int main() {
  // Known-good Modbus frame: read 2 holding registers at 0 from slave 1 -> CRC C4 0B
  auto f = build_read(1, 0, 2);
  CHECK(f.size() == 8);
  CHECK(f[6] == 0xC4 && f[7] == 0x0B);

  // Write single register 18 = 1 (output on): 01 06 00 12 00 01 E8 0F
  auto w = build_write_single(1, 18, 1);
  CHECK(w[6] == 0xE8 && w[7] == 0x0F);

  // Write multiple frame layout
  auto wm = build_write_multiple(1, 48, {2026, 12, 9, 13, 5, 0});
  CHECK(wm.size() == 7 + 12 + 2);
  CHECK(wm[1] == 0x10 && wm[5] == 6 && wm[6] == 12);
  CHECK(crc16(wm.data(), wm.size()) == 0);  // CRC over frame+CRC is 0

  std::vector<uint16_t> out;
  uint8_t exc = 0;

  // Read response: 2 registers 60301, 0x1234
  std::vector<uint8_t> rsp{1, 3, 4, 0xEB, 0x8D, 0x12, 0x34};
  append_crc(rsp);
  CHECK(parse_response(rsp, 1, 3, 0, 2, out, exc) == ParseResult::OK);
  CHECK(out.size() == 2 && out[0] == 60301 && out[1] == 0x1234);

  // Incomplete
  std::vector<uint8_t> part(rsp.begin(), rsp.begin() + 5);
  CHECK(parse_response(part, 1, 3, 0, 2, out, exc) == ParseResult::INCOMPLETE);

  // Bad CRC
  auto bad = rsp;
  bad.back() ^= 0xFF;
  CHECK(parse_response(bad, 1, 3, 0, 2, out, exc) == ParseResult::BAD_CRC);

  // Wrong address / wrong byte count
  auto wrong = rsp;
  wrong[0] = 2;
  CHECK(parse_response(wrong, 1, 3, 0, 2, out, exc) == ParseResult::MISMATCH);
  CHECK(parse_response(rsp, 1, 3, 0, 3, out, exc) == ParseResult::MISMATCH);

  // Exception response
  std::vector<uint8_t> ex{1, 0x83, 0x02};
  append_crc(ex);
  CHECK(parse_response(ex, 1, 3, 0, 2, out, exc) == ParseResult::EXCEPTION && exc == 2);

  // Write echo
  CHECK(parse_response(w, 1, 6, 18, 1, out, exc) == ParseResult::OK);
  CHECK(parse_response(w, 1, 6, 19, 1, out, exc) == ParseResult::MISMATCH);

  // Models and scaling
  auto m = model_from_id(60301);
  CHECK(m.known && std::string(m.name) == "RD6030" && m.v_div == 100 && m.i_div == 100);
  CHECK(std::string(model_from_id(60062).name) == "RD6006" && model_from_id(60062).i_div == 1000);
  CHECK(std::string(model_from_id(60065).name) == "RD6006P");
  auto p12 = model_from_id(60125);
  CHECK(current_divisor(p12, 0) == 10000 && current_divisor(p12, 1) == 1000);
  CHECK(current_divisor(m, 0) == 100);
  CHECK(!model_from_id(12345).known);

  CHECK(decode_temperature(0, 31) == 31.0f);
  CHECK(decode_temperature(1, 5) == -5.0f);
  CHECK(combine32(0x0001, 0x0002) == 0x00010002u);

  CHECK(encode_scaled(12.34f, 100) == 1234);
  CHECK(encode_scaled(0.015f, 1000) == 15);
  CHECK(encode_scaled(-1.0f, 100) == 0);
  CHECK(encode_scaled(1000.0f, 100) == 65535);
  CHECK(encode_scaled(29.99f, 100) == 2999);

  // Pending writes that may be merged past each other, and those that may not
  CHECK(write_order_matters(reg::OUTPUT, 1, reg::V_SET, 1) && write_order_matters(reg::V_SET, 1, reg::OUTPUT, 1));
  CHECK(write_order_matters(reg::PRESET, 1, reg::OVP, 1));
  CHECK(write_order_matters(reg::V_SET, 1, reg::OVP, 1) && write_order_matters(reg::OCP, 1, reg::I_SET, 1));
  CHECK(write_order_matters(84, 4, 86, 1) && write_order_matters(86, 1, 84, 4));  // overlap
  CHECK(!write_order_matters(84, 4, 88, 4));
  CHECK(!write_order_matters(reg::V_SET, 1, reg::I_SET, 1));
  CHECK(!write_order_matters(reg::OVP, 1, 86, 1));  // M0 and the active preset's limit

  // The preset recalled on the keypad, which register 19 doesn't tell (values as measured)
  {
    uint16_t r[REGISTER_CACHE_SIZE]{};
    bool ok[REGISTER_CACHE_SIZE];
    for (bool &b : ok)
      b = true;
    const uint16_t vi[10][2] = {{1500, 500}, {330, 10}, {330, 50}, {330, 100}, {500, 10},
                                {500, 50}, {500, 100}, {1200, 10}, {1200, 50}, {1200, 100}};
    for (int n = 0; n < 10; n++) {
      r[preset_register(n)] = vi[n][0];
      r[preset_register(n) + 1] = vi[n][1];
    }
    auto infer = [&](uint16_t said, uint16_t v, uint16_t i) {
      r[reg::PRESET] = said, r[reg::V_SET] = v, r[reg::I_SET] = i;
      return infer_preset(r, ok);
    };
    CHECK(infer(0, 500, 100) == 6);   // M6 on the keypad after power-on
    CHECK(infer(4, 500, 100) == 6);   // M4 over Modbus, then M6 on the keypad
    CHECK(infer(4, 500, 10) == 4 && infer(0, 1500, 500) == 0);  // nobody touched the keypad
    CHECK(infer(4, 1500, 500) == 0);
    CHECK(infer(4, 720, 10) == 4 && infer(0, 720, 10) == 0);    // setpoints over Modbus since then
    r[reg::M0_V] = 510, r[reg::M0_I] = 100;
    CHECK(infer(0, 510, 100) == 0 && infer(4, 510, 100) == 0);  // M6, then 5.10 V by hand
    r[preset_register(9)] = 500;                                // M9 = M6
    CHECK(infer(0, 500, 100) == PRESET_UNKNOWN);
    CHECK(infer(9, 500, 100) == 9);
    ok[preset_register(9)] = false;
    CHECK(infer(0, 500, 100) == 6);
    CHECK(infer(77, 500, 10) == 4);
  }

  if (failures == 0)
    std::printf("All protocol tests passed\n");
  return failures == 0 ? 0 : 1;
}
