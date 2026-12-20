// Small JSON reader for request bodies (REST API v1 and MCP). Framework-independent;
// host unit-testable. Bodies are capped well below what would make the tree large.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace esphome {
namespace riden_web {

struct JsonValue {
  enum Type : uint8_t { NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT };
  Type type{NUL};
  bool boolean{false};
  double number{0};
  std::string text;                // STRING: the decoded string; NUMBER: the literal as written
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

class JsonParser {
 public:
  JsonParser(const char *p, const char *end) : p_(p), end_(end) {}

  bool parse(JsonValue &out, std::string &error) {
    if (!this->value_(out, 0)) {
      error = this->error_.empty() ? "invalid JSON" : this->error_;
      return false;
    }
    this->ws_();
    if (this->p_ != this->end_) {
      error = "unexpected text after the JSON value";
      return false;
    }
    return true;
  }

 private:
  // Each level costs stack; MCP requests nest about 7 deep (_meta capabilities).
  static const int MAX_DEPTH = 10;

  void ws_() {
    while (this->p_ < this->end_ && (*this->p_ == ' ' || *this->p_ == '\t' || *this->p_ == '\n' || *this->p_ == '\r'))
      this->p_++;
  }
  bool fail_(const char *message) {
    if (this->error_.empty())
      this->error_ = message;
    return false;
  }
  bool literal_(const char *word) {
    const size_t n = strlen(word);
    if (size_t(this->end_ - this->p_) < n || memcmp(this->p_, word, n) != 0)
      return this->fail_("invalid JSON literal");
    this->p_ += n;
    return true;
  }

  bool value_(JsonValue &out, int depth) {
    this->ws_();
    if (this->p_ >= this->end_)
      return this->fail_("unexpected end of JSON");
    switch (*this->p_) {
      case '{':
        return this->object_(out, depth);
      case '[':
        return this->array_(out, depth);
      case '"':
        out.type = JsonValue::STRING;
        return this->string_(out.text);
      case 't':
        out.type = JsonValue::BOOL;
        out.boolean = true;
        return this->literal_("true");
      case 'f':
        out.type = JsonValue::BOOL;
        out.boolean = false;
        return this->literal_("false");
      case 'n':
        out.type = JsonValue::NUL;
        return this->literal_("null");
      default:
        return this->number_(out);
    }
  }

  bool object_(JsonValue &out, int depth) {
    if (depth >= MAX_DEPTH)
      return this->fail_("JSON nested too deeply");
    out.type = JsonValue::OBJECT;
    this->p_++;  // '{'
    this->ws_();
    if (this->p_ < this->end_ && *this->p_ == '}') {
      this->p_++;
      return true;
    }
    while (true) {
      this->ws_();
      if (this->p_ >= this->end_ || *this->p_ != '"')
        return this->fail_("expected a member name");
      std::string key;
      if (!this->string_(key))
        return false;
      this->ws_();
      if (this->p_ >= this->end_ || *this->p_ != ':')
        return this->fail_("expected ':'");
      this->p_++;
      out.keys.push_back(std::move(key));
      out.values.emplace_back();
      if (!this->value_(out.values.back(), depth + 1))
        return false;
      this->ws_();
      if (this->p_ < this->end_ && *this->p_ == ',') {
        this->p_++;
        continue;
      }
      if (this->p_ < this->end_ && *this->p_ == '}') {
        this->p_++;
        return true;
      }
      return this->fail_("expected ',' or '}'");
    }
  }

  bool array_(JsonValue &out, int depth) {
    if (depth >= MAX_DEPTH)
      return this->fail_("JSON nested too deeply");
    out.type = JsonValue::ARRAY;
    this->p_++;  // '['
    this->ws_();
    if (this->p_ < this->end_ && *this->p_ == ']') {
      this->p_++;
      return true;
    }
    while (true) {
      out.values.emplace_back();
      if (!this->value_(out.values.back(), depth + 1))
        return false;
      this->ws_();
      if (this->p_ < this->end_ && *this->p_ == ',') {
        this->p_++;
        continue;
      }
      if (this->p_ < this->end_ && *this->p_ == ']') {
        this->p_++;
        return true;
      }
      return this->fail_("expected ',' or ']'");
    }
  }

  static int hex_(char c) {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
      return c - 'A' + 10;
    return -1;
  }
  bool hex4_(uint32_t &out) {
    if (this->end_ - this->p_ < 4)
      return this->fail_("bad \\u escape");
    out = 0;
    for (int k = 0; k < 4; k++) {
      const int h = hex_(*this->p_++);
      if (h < 0)
        return this->fail_("bad \\u escape");
      out = out * 16 + uint32_t(h);
    }
    return true;
  }
  static void utf8_(std::string &out, uint32_t cp) {
    if (cp < 0x80) {
      out += char(cp);
    } else if (cp < 0x800) {
      out += char(0xC0 | (cp >> 6));
      out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += char(0xE0 | (cp >> 12));
      out += char(0x80 | ((cp >> 6) & 0x3F));
      out += char(0x80 | (cp & 0x3F));
    } else {
      out += char(0xF0 | (cp >> 18));
      out += char(0x80 | ((cp >> 12) & 0x3F));
      out += char(0x80 | ((cp >> 6) & 0x3F));
      out += char(0x80 | (cp & 0x3F));
    }
  }

  bool string_(std::string &out) {
    this->p_++;  // '"'
    while (this->p_ < this->end_) {
      const char c = *this->p_++;
      if (c == '"')
        return true;
      if (static_cast<unsigned char>(c) < 0x20)
        return this->fail_("control character in a string");
      if (c != '\\') {
        out += c;
        continue;
      }
      if (this->p_ >= this->end_)
        break;
      const char e = *this->p_++;
      switch (e) {
        case '"':
        case '\\':
        case '/':
          out += e;
          break;
        case 'b':
          out += '\b';
          break;
        case 'f':
          out += '\f';
          break;
        case 'n':
          out += '\n';
          break;
        case 'r':
          out += '\r';
          break;
        case 't':
          out += '\t';
          break;
        case 'u': {
          uint32_t cp;
          if (!this->hex4_(cp))
            return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {  // high surrogate: a low one must follow
            uint32_t lo;
            if (this->end_ - this->p_ < 6 || this->p_[0] != '\\' || this->p_[1] != 'u')
              return this->fail_("unpaired surrogate");
            this->p_ += 2;
            if (!this->hex4_(lo) || lo < 0xDC00 || lo > 0xDFFF)
              return this->fail_("unpaired surrogate");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return this->fail_("unpaired surrogate");
          }
          utf8_(out, cp);
          break;
        }
        default:
          return this->fail_("bad escape in a string");
      }
    }
    return this->fail_("unterminated string");
  }

  bool number_(JsonValue &out) {
    const char *start = this->p_;
    if (this->p_ < this->end_ && *this->p_ == '-')
      this->p_++;
    if (this->p_ >= this->end_ || !(*this->p_ >= '0' && *this->p_ <= '9'))
      return this->fail_("invalid JSON value");
    if (*this->p_ == '0') {
      this->p_++;
    } else {
      while (this->p_ < this->end_ && *this->p_ >= '0' && *this->p_ <= '9')
        this->p_++;
    }
    if (this->p_ < this->end_ && *this->p_ == '.') {
      this->p_++;
      if (this->p_ >= this->end_ || !(*this->p_ >= '0' && *this->p_ <= '9'))
        return this->fail_("invalid number");
      while (this->p_ < this->end_ && *this->p_ >= '0' && *this->p_ <= '9')
        this->p_++;
    }
    if (this->p_ < this->end_ && (*this->p_ == 'e' || *this->p_ == 'E')) {
      this->p_++;
      if (this->p_ < this->end_ && (*this->p_ == '+' || *this->p_ == '-'))
        this->p_++;
      if (this->p_ >= this->end_ || !(*this->p_ >= '0' && *this->p_ <= '9'))
        return this->fail_("invalid number");
      while (this->p_ < this->end_ && *this->p_ >= '0' && *this->p_ <= '9')
        this->p_++;
    }
    out.type = JsonValue::NUMBER;
    out.text.assign(start, this->p_ - start);
    out.number = strtod(out.text.c_str(), nullptr);
    if (!std::isfinite(out.number))
      return this->fail_("number out of range");
    return true;
  }

  const char *p_;
  const char *end_;
  std::string error_;
};

}  // namespace detail

// Parses `text` (one JSON value, optionally surrounded by whitespace).
inline bool json_parse(const std::string &text, JsonValue &out, std::string &error) {
  out = JsonValue{};
  detail::JsonParser parser(text.data(), text.data() + text.size());
  return parser.parse(out, error);
}

}  // namespace riden_web
}  // namespace esphome
