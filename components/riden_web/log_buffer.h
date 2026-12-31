// Recent log lines kept in RAM for the web page's Debug section. Framework-independent;
// host unit-testable. Not thread-safe: the owner locks around push()/render().
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>

#include "riden_web_api.h"

namespace esphome {
namespace riden_web {

static const size_t LOG_BUFFER_BYTES = 12 * 1024;  // text kept, all lines together
static const size_t LOG_LINE_MAX = 256;            // longer lines are cut
static const char *const LOG_HIDDEN = "***";       // in place of a password
static const size_t LOG_PAGE_MAX = 100;            // lines per API response

class LogBuffer {
 public:
  // Adds one formatted log line; ANSI colour codes and line ends are dropped. Passwords are replaced by ***:
  // what ESPHome marks as concealed (LOG_SECRET), and `secret` wherever it appears.
  void push(uint8_t level, const char *message, size_t len, const std::string &secret = "") {
    std::string text;
    text.reserve(len);
    bool concealed = false;
    for (size_t k = 0; k < len; k++) {
      const char c = message[k];
      if (c == '\x1b') {  // ESC [ ... m
        const size_t start = k;
        while (k < len && message[k] != 'm')
          k++;
        const std::string code(message + start, k - start);
        if (code == "\x1b[8" && !concealed) {
          text += LOG_HIDDEN;
          concealed = true;
        } else if (code == "\x1b[28" || code == "\x1b[0") {
          concealed = false;
        }
        continue;
      }
      if (concealed || c == '\r' || c == '\n')
        continue;
      text += c;
    }
    if (!secret.empty()) {
      for (size_t at = 0; (at = text.find(secret, at)) != std::string::npos; at += strlen(LOG_HIDDEN))
        text.replace(at, secret.size(), LOG_HIDDEN);
    }
    if (text.size() > LOG_LINE_MAX)
      text.resize(LOG_LINE_MAX);
    this->bytes_ += text.size();
    this->lines_.push_back({++this->total_, level, std::move(text)});
    while (this->bytes_ > LOG_BUFFER_BYTES && !this->lines_.empty()) {
      this->bytes_ -= this->lines_.front().text.size();
      this->lines_.pop_front();
    }
  }

  // {"next":<seq of the last line returned>,"more":bool,"lines":[[seq,level,"text"],...]}
  // with the lines after `after` (all held lines if `after` is older than the oldest).
  std::string render(uint32_t after) const {
    JsonWriter j;
    j.begin_object();
    size_t begin = 0;
    while (begin < this->lines_.size() && this->lines_[begin].seq <= after)
      begin++;
    const size_t end = begin + LOG_PAGE_MAX < this->lines_.size() ? begin + LOG_PAGE_MAX : this->lines_.size();
    j.key("next");
    j.integer(end > begin ? this->lines_[end - 1].seq : (after > this->total_ ? this->total_ : after));
    j.key("more");
    j.boolean(end < this->lines_.size());
    j.key("lines");
    j.begin_array();
    for (size_t k = begin; k < end; k++) {
      const Line &l = this->lines_[k];
      j.begin_array();
      j.integer(l.seq);
      j.integer(l.level);
      j.string(l.text.c_str());
      j.end_array();
    }
    j.end_array();
    j.end_object();
    return j.str();
  }

  size_t size() const { return this->lines_.size(); }
  size_t bytes() const { return this->bytes_; }

 private:
  struct Line {
    uint32_t seq;
    uint8_t level;
    std::string text;
  };
  std::deque<Line> lines_;
  size_t bytes_{0};
  uint32_t total_{0};
};

}  // namespace riden_web
}  // namespace esphome
