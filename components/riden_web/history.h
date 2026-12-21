// Short measurement history kept in the dongle's RAM (never in flash), so a web page
// opened later can show what happened while no page was open. Framework-independent;
// host unit-testable. Not thread-safe: the owner locks around push()/render.
#pragma once

#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "riden_web_api.h"

namespace esphome {
namespace riden_web {

static const int16_t HISTORY_NO_TEMP = INT16_MIN;  // temperature not available (e.g. no probe)
static const size_t HISTORY_MAX_SAMPLES = 2880;    // bounds the RAM used (about 80 KB)
static const size_t HISTORY_PAGE_MAX = 240;        // samples per API response (about 12 KB of JSON)

// Raw register values, decoded with the model's divisors when served.
struct HistorySample {
  uint32_t t_ms;     // millis() when recorded
  uint32_t p;        // output power (regs 12-13)
  uint32_t ah, wh;   // counters (mAh, mWh)
  uint16_t v, i;     // output voltage / current
  uint16_t vin;      // input voltage
  int16_t t_int;     // internal temperature, whole °C
  int16_t t_ext;     // probe temperature, whole °C, or HISTORY_NO_TEMP
};

// Fixed-size ring of samples, oldest first. Every sample ever pushed gets a sequence
// number (1, 2, ...), so a reader can page with "after <seq>" while new samples arrive.
class HistoryBuffer {
 public:
  void init(size_t capacity) {
    if (capacity > HISTORY_MAX_SAMPLES)
      capacity = HISTORY_MAX_SAMPLES;
    this->buf_.reset(capacity != 0 ? new HistorySample[capacity] : nullptr);  // NOLINT
    this->cap_ = capacity;
    this->start_ = this->count_ = 0;
    this->total_ = 0;
  }
  size_t capacity() const { return this->cap_; }
  size_t size() const { return this->count_; }
  uint32_t total() const { return this->total_; }
  // Sequence number of the oldest sample held (valid if size() > 0).
  uint32_t first_seq() const { return this->total_ - uint32_t(this->count_) + 1; }

  void push(const HistorySample &s) {
    if (this->cap_ == 0)
      return;
    if (this->count_ < this->cap_) {
      this->buf_[(this->start_ + this->count_) % this->cap_] = s;
      this->count_++;
    } else {
      this->buf_[this->start_] = s;  // overwrite the oldest
      this->start_ = (this->start_ + 1) % this->cap_;
    }
    this->total_++;
  }
  // k = 0 is the oldest sample held.
  const HistorySample &at(size_t k) const { return this->buf_[(this->start_ + k) % this->cap_]; }
  // Index of the first sample with a sequence number above `after` (size() if none).
  size_t index_after(uint32_t after) const {
    if (this->count_ == 0)
      return 0;
    const uint32_t first = this->first_seq();
    if (after < first)
      return 0;
    const uint32_t k = after - first + 1;
    return k > this->count_ ? this->count_ : k;
  }

 private:
  std::unique_ptr<HistorySample[]> buf_;
  size_t cap_{0}, start_{0}, count_{0};
  uint32_t total_{0};
};

// Collects the readings of one history interval: V/A/W/V-in are averaged, so a short
// spike still moves the line; counters and temperatures take the latest value.
class HistoryBucket {
 public:
  void add(uint16_t v, uint16_t i, uint32_t p, uint16_t vin) {
    this->sv_ += v;
    this->si_ += i;
    this->sp_ += p;
    this->svin_ += vin;
    this->n_++;
  }
  bool empty() const { return this->n_ == 0; }
  HistorySample take(uint32_t t_ms, uint32_t ah, uint32_t wh, int16_t t_int, int16_t t_ext) {
    HistorySample s{};
    s.t_ms = t_ms;
    if (this->n_ != 0) {
      s.v = uint16_t((this->sv_ + this->n_ / 2) / this->n_);
      s.i = uint16_t((this->si_ + this->n_ / 2) / this->n_);
      s.p = uint32_t((this->sp_ + this->n_ / 2) / this->n_);
      s.vin = uint16_t((this->svin_ + this->n_ / 2) / this->n_);
    }
    s.ah = ah;
    s.wh = wh;
    s.t_int = t_int;
    s.t_ext = t_ext;
    this->reset();
    return s;
  }
  void reset() { this->sv_ = this->si_ = this->sp_ = this->svin_ = this->n_ = 0; }

 private:
  uint64_t sv_{0}, si_{0}, sp_{0}, svin_{0}, n_{0};
};

// A whole-degree temperature for the history (HISTORY_NO_TEMP if not plausible).
inline int16_t history_temperature(uint16_t sign, uint16_t value) {
  const float t = riden::decode_temperature(sign, value);
  return riden::temperature_valid(t) ? int16_t(std::lround(t)) : HISTORY_NO_TEMP;
}

// One page of history as JSON:
//   {"now_ms":…, "step_s":5, "size":…, "next":<seq of the last sample returned>, "more":bool,
//    "samples":[[age_s, V, A, W, Wh, Ah, °C, probe °C|null, V in], …]}
// age_s is relative to now_ms, so the page needs no clock on the dongle.
inline std::string render_history(const HistoryBuffer &h, const Snapshot &s, uint32_t now_ms, uint32_t step_ms,
                                  uint32_t after, size_t limit) {
  if (limit == 0 || limit > HISTORY_PAGE_MAX)
    limit = HISTORY_PAGE_MAX;
  const ModelInfo &m = s.model;
  const float i_div = s.current_div();
  const int vd = riden::decimals_for(m.v_div);
  const int id = riden::decimals_for(i_div);
  const int pd = riden::decimals_for(m.p_div);
  // Values can only be decoded once the model is known.
  const size_t begin = s.model_detected ? h.index_after(after) : h.size();
  const size_t end = begin + limit < h.size() ? begin + limit : h.size();

  JsonWriter j;
  j.begin_object();
  j.key("now_ms");
  j.integer(now_ms);
  j.key("step_s");
  j.number(step_ms / 1000.0, step_ms % 1000 == 0 ? 0 : 1);
  j.key("size");
  j.integer((long long) h.size());
  j.key("next");
  j.integer(end > begin ? (long long) h.first_seq() + (long long) end - 1 : (long long) after);
  j.key("more");
  j.boolean(end < h.size());
  j.key("samples");
  j.begin_array();
  for (size_t k = begin; k < end; k++) {
    const HistorySample &x = h.at(k);
    j.begin_array();
    j.number((now_ms - x.t_ms) / 1000.0, 1);
    j.number(x.v / m.v_div, vd);
    j.number(x.i / i_div, id);
    j.number(x.p / m.p_div, pd);
    j.number(x.wh / 1000.0, 3);
    j.number(x.ah / 1000.0, 3);
    if (x.t_int == HISTORY_NO_TEMP) {
      j.null();
    } else {
      j.integer(x.t_int);
    }
    if (x.t_ext == HISTORY_NO_TEMP) {
      j.null();
    } else {
      j.integer(x.t_ext);
    }
    j.number(x.vin / m.v_in_div, 2);
    j.end_array();
  }
  j.end_array();
  j.end_object();
  return j.str();
}

}  // namespace riden_web
}  // namespace esphome
