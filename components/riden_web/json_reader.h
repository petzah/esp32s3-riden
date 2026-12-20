// JSON request bodies (REST API v1 and MCP), parsed with ArduinoJson: the library ESPHome's
// json component uses, already in the firmware for the update check. The document is turned
// into the small JsonValue tree the API code works with. Framework-independent apart from
// ArduinoJson; host unit-testable (tests/unit.sh fetches the same version).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// The same settings as ESPHome's json component (json_util.h).
#ifndef ARDUINOJSON_ENABLE_STD_STRING
#define ARDUINOJSON_ENABLE_STD_STRING 1  // NOLINT
#endif
#ifndef ARDUINOJSON_USE_LONG_LONG
#define ARDUINOJSON_USE_LONG_LONG 1  // NOLINT
#endif
#include <ArduinoJson.h>

namespace esphome {
namespace riden_web {

// Each level costs stack while parsing and converting; MCP requests nest about 7 deep
// (_meta client capabilities).
static const uint8_t JSON_MAX_DEPTH = 10;

struct JsonValue {
  enum Type : uint8_t { NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT };
  Type type{NUL};
  bool boolean{false};
  double number{0};
  std::string text;                // STRING: the string; NUMBER: the number as text (integers exact)
  std::vector<std::string> keys;   // OBJECT: member names, in order
  std::vector<JsonValue> values;   // OBJECT: member values; ARRAY: items

  bool is(Type t) const { return this->type == t; }
  // The member `key` of an object, or nullptr (also for non-objects).
  const JsonValue *get(const char *key) const {
    if (this->type != OBJECT)
      return nullptr;
    for (size_t k = 0; k < this->keys.size(); k++) {
      if (this->keys[k] == key)
        return &this->values[k];
    }
    return nullptr;
  }
};

namespace detail {

// The shortest text that reads back as the same number. ArduinoJson keeps a decimal as a 32-bit
// float when that is precise enough (0.1 is then 0.100000001...): such a value gets the shortest
// text that reads back as that float ("0.1"), as the API's own parsers read floats.
inline std::string shortest_text(double value) {
  char buf[32];
  const float f = static_cast<float>(value);
  const bool is_float = static_cast<double>(f) == value;
  for (int digits = is_float ? 6 : 15; digits <= 17; digits++) {
    snprintf(buf, sizeof(buf), "%.*g", digits, value);
    if (is_float ? strtof(buf, nullptr) == f : strtod(buf, nullptr) == value)
      break;
  }
  return buf;
}

inline bool json_convert(ArduinoJson::JsonVariantConst v, JsonValue &out, std::string &error) {
  if (v.isNull()) {
    out.type = JsonValue::NUL;
  } else if (v.is<bool>()) {
    out.type = JsonValue::BOOL;
    out.boolean = v.as<bool>();
  } else if (v.is<long long>()) {
    out.type = JsonValue::NUMBER;
    out.number = double(v.as<long long>());
    out.text = std::to_string(v.as<long long>());
  } else if (v.is<unsigned long long>()) {
    out.type = JsonValue::NUMBER;
    out.number = double(v.as<unsigned long long>());
    out.text = std::to_string(v.as<unsigned long long>());
  } else if (v.is<double>()) {
    out.type = JsonValue::NUMBER;
    out.number = v.as<double>();
    if (!std::isfinite(out.number)) {
      error = "number out of range";
      return false;
    }
    out.text = shortest_text(out.number);
  } else if (v.is<ArduinoJson::JsonString>()) {
    out.type = JsonValue::STRING;
    const ArduinoJson::JsonString s = v.as<ArduinoJson::JsonString>();
    out.text.assign(s.c_str(), s.size());
  } else if (v.is<ArduinoJson::JsonArrayConst>()) {
    out.type = JsonValue::ARRAY;
    for (ArduinoJson::JsonVariantConst item : v.as<ArduinoJson::JsonArrayConst>()) {
      out.values.emplace_back();
      if (!json_convert(item, out.values.back(), error))
        return false;
    }
  } else if (v.is<ArduinoJson::JsonObjectConst>()) {
    out.type = JsonValue::OBJECT;
    for (ArduinoJson::JsonPairConst kv : v.as<ArduinoJson::JsonObjectConst>()) {
      out.keys.emplace_back(kv.key().c_str(), kv.key().size());
      out.values.emplace_back();
      if (!json_convert(kv.value(), out.values.back(), error))
        return false;
    }
  } else {
    error = "unsupported JSON value";
    return false;
  }
  return true;
}

}  // namespace detail

// Parses `text` (one JSON value). On failure `error` says why, briefly.
inline bool json_parse(const std::string &text, JsonValue &out, std::string &error) {
  out = JsonValue{};
  ArduinoJson::JsonDocument doc;
  const ArduinoJson::DeserializationError err =
      ArduinoJson::deserializeJson(doc, text, ArduinoJson::DeserializationOption::NestingLimit(JSON_MAX_DEPTH));
  switch (err.code()) {
    case ArduinoJson::DeserializationError::Ok:
      return detail::json_convert(doc.as<ArduinoJson::JsonVariantConst>(), out, error);
    case ArduinoJson::DeserializationError::EmptyInput:
      error = "empty";
      return false;
    case ArduinoJson::DeserializationError::IncompleteInput:
      error = "unexpected end of JSON";
      return false;
    case ArduinoJson::DeserializationError::TooDeep:
      error = "JSON nested too deeply";
      return false;
    case ArduinoJson::DeserializationError::NoMemory:
      error = "out of memory";
      return false;
    default:
      error = "syntax error";
      return false;
  }
}

}  // namespace riden_web
}  // namespace esphome
