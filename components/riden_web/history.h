// Measurement history kept in the dongle's RAM (never in flash), so a web page opened
// later can show what happened while no page was open: fine samples for the last hours and
// coarse aggregates (average, lowest, highest) for the last day. Framework-independent;
// host unit-testable. Not thread-safe: the owner locks around push()/render.
#pragma once

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <type_traits>

#include "riden_web_api.h"

namespace esphome {
namespace riden_web {

static const int16_t HISTORY_NO_TEMP = INT16_MIN;  // temperature not available (e.g. no probe)
static const size_t HISTORY_MAX_SAMPLES = 2880;    // bounds the RAM used (about 80 KB)
static const size_t HISTORY_PAGE_MAX = 240;        // samples per API response (about 12 KB of JSON)
static const size_t AGGREGATE_MAX_SAMPLES = 720;   // bounds the RAM used (about 35 KB)
static const size_t AGGREGATE_PAGE_MAX = 120;      // aggregates per API response (about 12 KB of JSON)
// Samples older than this are dropped: millis() wraps after 49.7 days, and then an old sample
// (nothing is recorded while the keypad is released) would look new.
static const uint32_t HISTORY_MAX_AGE_MS = 1UL << 31;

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

// A longer interval in one sample: the averages above, plus the lowest and highest reading,
// so a short peak or dip stays visible.
struct AggregateSample : HistorySample {
  uint32_t p_min, p_max;
  uint16_t v_min, v_max;
  uint16_t i_min, i_max;
  uint16_t vin_min, vin_max;
};

// Fixed-size ring of samples, oldest first. Every sample ever pushed gets a sequence
// number (1, 2, ...), so a reader can page with "after <seq>" while new samples arrive.
template<typename Sample, size_t MAX_SAMPLES> class SampleRing {
 public:
  void init(size_t capacity) {
    capacity = std::min(capacity, MAX_SAMPLES);
    this->buf_.reset(capacity != 0 ? new (std::nothrow) Sample[capacity] : nullptr);  // NOLINT
    if (this->buf_ == nullptr)
      capacity = 0;  // off, or not enough RAM: run without
    this->cap_ = capacity;
    this->start_ = this->count_ = 0;
    this->total_ = 0;
  }
  size_t capacity() const { return this->cap_; }
  size_t size() const { return this->count_; }
  uint32_t total() const { return this->total_; }
  // Sequence number of the oldest sample held (valid if size() > 0).
  uint32_t first_seq() const { return this->total_ - uint32_t(this->count_) + 1; }

  void push(const Sample &s) {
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
  bool oldest_expired(uint32_t now_ms) const {
    return this->count_ != 0 && now_ms - this->at(0).t_ms > HISTORY_MAX_AGE_MS;
  }
  void pop_oldest() {
    if (this->count_ == 0)
      return;
    this->start_ = (this->start_ + 1) % this->cap_;
    this->count_--;
  }
  // k = 0 is the oldest sample held.
  const Sample &at(size_t k) const { return this->buf_[(this->start_ + k) % this->cap_]; }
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
  std::unique_ptr<Sample[]> buf_;
  size_t cap_{0}, start_{0}, count_{0};
  uint32_t total_{0};
};
using HistoryBuffer = SampleRing<HistorySample, HISTORY_MAX_SAMPLES>;
using AggregateBuffer = SampleRing<AggregateSample, AGGREGATE_MAX_SAMPLES>;

// Collects the readings of one history interval: V/A/W/V-in are averaged, so a short
// spike still moves the line; counters and temperatures take the latest value.
class HistoryBucket {
 public:
  void add(uint16_t v, uint16_t i, uint32_t p, uint16_t vin) {
    if (this->n_ == 0) {
      this->ext_.v_min = this->ext_.v_max = v;
      this->ext_.i_min = this->ext_.i_max = i;
      this->ext_.p_min = this->ext_.p_max = p;
      this->ext_.vin_min = this->ext_.vin_max = vin;
    }
    this->ext_.v_min = std::min(this->ext_.v_min, v);
    this->ext_.v_max = std::max(this->ext_.v_max, v);
    this->ext_.i_min = std::min(this->ext_.i_min, i);
    this->ext_.i_max = std::max(this->ext_.i_max, i);
    this->ext_.p_min = std::min(this->ext_.p_min, p);
    this->ext_.p_max = std::max(this->ext_.p_max, p);
    this->ext_.vin_min = std::min(this->ext_.vin_min, vin);
    this->ext_.vin_max = std::max(this->ext_.vin_max, vin);
    this->sv_ += v;
    this->si_ += i;
    this->sp_ += p;
    this->svin_ += vin;
    this->n_++;
  }
  bool empty() const { return this->n_ == 0; }
  // The interval's averages with its lowest and highest readings (a HistorySample is its first part).
  AggregateSample take(uint32_t t_ms, uint32_t ah, uint32_t wh, int16_t t_int, int16_t t_ext) {
    AggregateSample s = this->ext_;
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
  void reset() {
    this->sv_ = this->si_ = this->sp_ = this->svin_ = this->n_ = 0;
    this->ext_ = AggregateSample{};
  }

 private:
  uint64_t sv_{0}, si_{0}, sp_{0}, svin_{0}, n_{0};
  AggregateSample ext_{};  // only the lowest and highest readings are used
};

// A whole-degree temperature for the history (HISTORY_NO_TEMP if not plausible).
inline int16_t history_temperature(uint16_t sign, uint16_t value) {
  const float t = riden::decode_temperature(sign, value);
  return riden::temperature_valid(t) ? int16_t(std::lround(t)) : HISTORY_NO_TEMP;
}

// One page of history as JSON:
//   {"now_ms":…, "step_s":5, "size":…, "next":<seq of the last sample returned>, "more":bool,
//    "samples":[[age_s, V, A, W, Wh, Ah, °C, probe °C|null, V in], …]}
// Aggregates have 8 more columns: …, V min, V max, A min, A max, W min, W max, V in min, V in max.
// age_s is relative to now_ms, so the page needs no clock on the dongle.
template<typename Sample, size_t MAX_SAMPLES>
std::string render_history(const SampleRing<Sample, MAX_SAMPLES> &h, const Snapshot &s, uint32_t now_ms,
                           uint32_t step_ms, uint32_t after, size_t limit) {
  constexpr bool AGGREGATE = std::is_same<Sample, AggregateSample>::value;
  const size_t page_max = AGGREGATE ? AGGREGATE_PAGE_MAX : HISTORY_PAGE_MAX;
  if (limit == 0 || limit > page_max)
    limit = page_max;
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
    const Sample &x = h.at(k);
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
    if constexpr (AGGREGATE) {
      j.number(x.v_min / m.v_div, vd);
      j.number(x.v_max / m.v_div, vd);
      j.number(x.i_min / i_div, id);
      j.number(x.i_max / i_div, id);
      j.number(x.p_min / m.p_div, pd);
      j.number(x.p_max / m.p_div, pd);
      j.number(x.vin_min / m.v_in_div, 2);
      j.number(x.vin_max / m.v_in_div, 2);
    }
    j.end_array();
  }
  j.end_array();
  j.end_object();
  return j.str();
}

// The history as the HTTP handlers get it; locked by the caller while they use it.
struct HistoryView {
  const HistoryBuffer *samples{nullptr};  // nullptr: no history is kept
  uint32_t step_ms{0};
  const AggregateBuffer *aggregates{nullptr};  // set whenever `samples` is; may be empty
  uint32_t aggregate_step_ms{0};
  uint32_t now_ms{0};
};

// Answers GET …/history: ?after=<seq>&limit=<n>, and aggregate=1 for the coarse, long history.
inline std::string render_history_request(const ParamGetter &params, const HistoryView &h, const Snapshot &s) {
  std::string text;
  uint32_t after = 0, limit = 0;
  if (params("after", text) && !detail::parse_uint(text, after))
    after = 0;
  if (params("limit", text) && !detail::parse_uint(text, limit))
    limit = 0;
  if (params("aggregate", text) && text == "1")
    return render_history(*h.aggregates, s, h.now_ms, h.aggregate_step_ms, after, limit);
  return render_history(*h.samples, s, h.now_ms, h.step_ms, after, limit);
}

}  // namespace riden_web
}  // namespace esphome
