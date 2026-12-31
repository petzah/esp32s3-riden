#include "riden.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

namespace esphome {
namespace riden {

static const char *const TAG = "riden";

// Consecutive failed transactions before the PSU is considered offline.
static const uint8_t MAX_FAILURES = 3;
// Keypad released: after a failed check, check again this soon (a lost reply must not count as an
// absent PSU until the next regular check, up to 10 min later). No answer, so no keypad lock either.
static const uint32_t RECHECK_S = 5;
// Attempts for a write before it is dropped.
static const uint8_t MAX_WRITE_ATTEMPTS = 3;
// Upper bound for queued requests; protects memory if the PSU stalls.
static const size_t MAX_QUEUE = 16;
// Longest valid response is 5 + 2 * 20 bytes; anything beyond is noise.
static const size_t MAX_RX = 64;

void Riden::setup() {
  this->yaml_address_ = this->address_;
  this->yaml_baud_rate_ = this->parent_->get_baud_rate();
  this->link_pref_ = global_preferences->make_preference<LinkSettings>(fnv1_hash("riden_link_v1"));
  LinkSettings saved{};
  if (this->link_pref_.load(&saved) && saved.address >= 1 && saved.address <= 247 && saved.baud_rate >= 1200 &&
      saved.baud_rate <= 1000000) {
    ESP_LOGI(TAG, "Using stored link settings: address %u, %" PRIu32 " baud", saved.address, saved.baud_rate);
    this->apply_link_(saved.address, saved.baud_rate);
    this->link_overridden_ = saved.address != this->yaml_address_ || saved.baud_rate != this->yaml_baud_rate_;
  }
  // Separate preference so the link settings above keep their stored format.
  this->yaml_update_interval_ = this->get_update_interval();
  this->poll_pref_ = global_preferences->make_preference<uint32_t>(fnv1_hash("riden_poll_v1"));
  uint32_t interval = 0;
  if (this->poll_pref_.load(&interval) && interval >= POLL_INTERVAL_MIN_MS && interval <= POLL_INTERVAL_MAX_MS) {
    ESP_LOGI(TAG, "Using stored poll interval: %" PRIu32 " ms", interval);
    this->apply_poll_interval_(interval);
  }
  this->ha_report_pref_ = global_preferences->make_preference<uint32_t>(fnv1_hash("riden_ha_report_v1"));
  uint32_t report = 0;
  if (this->ha_report_pref_.load(&report) && ha_report_index(report) >= 0)
    this->ha_report_s_ = report;
  this->released_check_pref_ = global_preferences->make_preference<uint32_t>(fnv1_hash("riden_released_check_v1"));
  uint32_t check = 0;
  if (this->released_check_pref_.load(&check) && released_check_index(check) >= 0)
    this->released_check_s_ = check;
  // The model seen last time: entity limits (e.g. Home Assistant number ranges) fit it from
  // boot on, before the PSU is read (with the keypad released that may be much later).
  this->model_pref_ = global_preferences->make_preference<uint32_t>(fnv1_hash("riden_model_v1"));
  uint32_t model_id = 0;
  if (this->model_pref_.load(&model_id) && model_from_id(model_id).known) {
    this->stored_model_id_ = model_id;
    ESP_LOGI(TAG, "Last PSU seen: %s (id %" PRIu32 ")", model_from_id(model_id).name, model_id);
    this->notify_model_(model_from_id(model_id));
  }
  this->firmware_pref_ = global_preferences->make_preference<uint16_t>(fnv1_hash("riden_psu_firmware_v1"));
  uint16_t firmware = 0;
  if (this->firmware_pref_.load(&firmware))
    this->stored_firmware_ = firmware;
#ifdef USE_TIME
  if (this->time_ != nullptr) {
    this->time_->add_on_time_sync_callback([this]() { this->clock_sync_pending_ = true; });
  }
#endif
  if (this->connected_ != nullptr)
    this->connected_->publish_initial_state(false);
  // After a firmware update, return to the mode from before it (stored only by the
  // update and cleared again here); after any other boot use remote_control_on_boot.
  this->ota_resume_pref_ = global_preferences->make_preference<uint32_t>(fnv1_hash("riden_ota_resume_v1"));
  uint32_t resume = OTA_RESUME_NONE;
  if (this->ota_resume_pref_.load(&resume) && resume != OTA_RESUME_NONE) {
    if (resume == OTA_RESUME_REMOTE || resume == OTA_RESUME_RELEASED) {
      this->paused_ = resume == OTA_RESUME_RELEASED;
      ESP_LOGI(TAG, "Restarted after a firmware update: remote control %s, as before the update",
               this->paused_ ? "off (keypad released)" : "on");
    }
    resume = OTA_RESUME_NONE;
    this->ota_resume_pref_.save(&resume);
    global_preferences->sync();
  }
#ifdef USE_OTA_STATE_LISTENER
  ota::get_global_ota_callback()->add_global_state_listener(this);
#endif
  if (this->paused_) {
    ESP_LOGI(TAG, "Keypad released: the PSU is not polled until remote control is turned on");
    this->publish_unavailable_("Front panel");
  }
  // Entities that don't depend on the PSU (HA reporting select) publish their state now.
  this->defer([this]() { this->notify_listeners_(); });
}

void Riden::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Riden RD60xx power supply:\n"
                "  Modbus address: %u\n"
                "  Baud rate: %" PRIu32 "%s\n"
                "  Response timeout: %" PRIu32 " ms\n"
                "  Turnaround time: %" PRIu32 " ms\n"
                "  Settings polled every %u updates\n"
                "  Home Assistant reporting: %s\n"
                "  Remote control: %s\n"
                "  Check while released: %s",
                this->address_, this->parent_->get_baud_rate(), this->link_overridden_ ? " (set via web UI)" : "",
                this->response_timeout_, this->turnaround_time_, this->config_poll_divider_,
                HA_REPORT_LABELS[std::max(0, ha_report_index(this->ha_report_s_))],
                this->paused_ ? "off (keypad released)" : "on",
                RELEASED_CHECK_LABELS[std::max(0, released_check_index(this->released_check_s_))]);
  LOG_UPDATE_INTERVAL(this);
  if (this->interval_overridden_)
    ESP_LOGCONFIG(TAG, "  (poll interval set via web UI)");
#ifdef USE_TIME
  ESP_LOGCONFIG(TAG, "  Clock sync: %s", this->time_ != nullptr ? "enabled" : "disabled");
#endif
  if (this->model_detected_)
    ESP_LOGCONFIG(TAG, "  Detected model: %s (id %u)", this->model_.name, this->regs_[reg::MODEL_ID]);
  LOG_SENSOR("  ", "Output Voltage", this->output_voltage_);
  LOG_SENSOR("  ", "Output Current", this->output_current_);
  LOG_SENSOR("  ", "Output Power", this->output_power_);
  LOG_SENSOR("  ", "Input Voltage", this->input_voltage_);
  LOG_SENSOR("  ", "Internal Temperature", this->internal_temperature_);
  LOG_SENSOR("  ", "Probe Temperature", this->probe_temperature_);
  LOG_SENSOR("  ", "Battery Voltage", this->battery_voltage_);
  LOG_SENSOR("  ", "Charge", this->charge_);
  LOG_SENSOR("  ", "Energy", this->energy_);
  LOG_BINARY_SENSOR("  ", "Connected", this->connected_);
  LOG_BINARY_SENSOR("  ", "Constant Current", this->constant_current_);
  LOG_BINARY_SENSOR("  ", "OVP Tripped", this->ovp_tripped_);
  LOG_BINARY_SENSOR("  ", "OCP Tripped", this->ocp_tripped_);
  LOG_BINARY_SENSOR("  ", "Keypad Locked", this->keypad_locked_);
  LOG_BINARY_SENSOR("  ", "Battery Mode", this->battery_mode_);
  LOG_TEXT_SENSOR("  ", "Model", this->model_text_);
  LOG_TEXT_SENSOR("  ", "Firmware Version", this->firmware_version_);
  LOG_TEXT_SENSOR("  ", "Serial Number", this->serial_number_);
  LOG_TEXT_SENSOR("  ", "Status", this->status_);
}

// ---------------------------------------------------------------------------
// Scheduling
// ---------------------------------------------------------------------------

void Riden::update() {
  if (this->paused_) {
    // Keypad released: stay silent, apart from the optional check that the PSU answers.
    // In setup mode always every setup_check_s, whatever Released Check says.
    uint32_t check_s = this->setup_mode_ ? this->setup_check_s_ : this->released_check_s_;
    if (this->consecutive_failures_ != 0)
      check_s = std::min(check_s, RECHECK_S);  // off (0) stays off
    if (check_s != 0 && this->queue_.empty() &&
        (this->last_check_ == 0 || millis() - this->last_check_ >= check_s * 1000)) {
      this->last_check_ = std::max<uint32_t>(millis(), 1);
      this->enqueue_poll_(RequestKind::INFO);
    }
    return;
  }
  if (!this->model_detected_) {
    // Nothing else is meaningful until we know the scaling.
    this->enqueue_poll_(RequestKind::INFO);
    return;
  }
  this->enqueue_poll_(RequestKind::STATUS);
  // The PSU answers only ~8 requests/s: the slow values (Ah, Wh, probe temperature) are read about
  // once a second, and the settings and presets on different updates, so that V/A keep their pace.
  const uint32_t battery_every = std::max<uint32_t>(1000 / std::max<uint32_t>(this->get_update_interval(), 1), 1);
  if (this->update_count_ % battery_every == 0)
    this->enqueue_poll_(RequestKind::BATTERY);
  const uint32_t every = this->config_poll_divider_, phase = this->update_count_ % every;
  const bool first = this->update_count_ == 0;  // just connected: everything at once
  if (phase == 0)
    this->enqueue_poll_(RequestKind::CONFIG);
  if (this->poll_presets_) {
    if (first || phase == every / 3)
      this->enqueue_poll_(RequestKind::PRESET_A);
    if (first || phase == every * 2 / 3)
      this->enqueue_poll_(RequestKind::PRESET_B);
  }
  this->update_count_++;
  this->poll_preset_check_();

  if (this->clock_sync_pending_)
    this->sync_clock();
}

void Riden::enqueue_poll_(RequestKind kind) {
  for (auto &r : this->queue_) {
    if (r.kind == kind)
      return;  // already pending; don't build a backlog on a slow PSU
  }
  if (this->queue_.size() >= MAX_QUEUE) {
    ESP_LOGW(TAG, "Request queue full, skipping poll");
    return;
  }
  Request r{kind, FC_READ_HOLDING, 0, 0, {}};
  switch (kind) {
    case RequestKind::INFO:
      r.start = BLOCK_INFO_START;
      r.count = BLOCK_INFO_COUNT;
      break;
    case RequestKind::STATUS:
      r.start = BLOCK_STATUS_START;
      r.count = BLOCK_STATUS_COUNT;
      break;
    case RequestKind::BATTERY:
      r.start = BLOCK_BATTERY_START;
      r.count = BLOCK_BATTERY_COUNT;
      break;
    case RequestKind::CONFIG:
      r.start = BLOCK_CONFIG_START;
      r.count = BLOCK_CONFIG_COUNT;
      break;
    case RequestKind::PRESET_A:
      r.start = BLOCK_PRESET_A_START;
      r.count = BLOCK_PRESET_A_COUNT;
      break;
    case RequestKind::PRESET_B:
      r.start = BLOCK_PRESET_B_START;
      r.count = BLOCK_PRESET_B_COUNT;
      break;
    default:
      return;
  }
  this->queue_.push_back(std::move(r));
}

void Riden::enqueue_write_(uint16_t start, std::vector<uint16_t> values) {
  if (this->setup_mode_) {
    ESP_LOGW(TAG, "Setup mode: write to register %u refused (no PSU access yet)", start);
    this->notify_listeners_();  // controls show the PSU's value again
    return;
  }
  if (this->paused_) {
    ESP_LOGI(TAG, "Write to register %u: resuming remote control", start);
    this->set_remote_control(true);
  }
  if (!this->online_) {
    ESP_LOGW(TAG, "Power supply is not connected, dropping write to register %u", start);
    return;
  }
  uint8_t fc = values.size() == 1 ? FC_WRITE_SINGLE : FC_WRITE_MULTIPLE;
  // The front request may be in flight; never touch it while busy.
  size_t first = this->busy_ ? 1 : 0;
  // Coalesce with a pending, identical-shape write (e.g. a dragged slider), newest first, but never
  // past a write whose order matters: "off", then "5 V and on" must not switch on before the 5 V.
  bool can_merge = true, only_setpoints = true;
  for (size_t i = this->queue_.size(); i-- > first && (can_merge || only_setpoints);) {
    auto &r = this->queue_[i];
    if (r.kind != RequestKind::WRITE)
      continue;
    if (r.start == start && r.values.size() == values.size()) {
      if (can_merge) {
        r.values = std::move(values);
        r.attempts = 0;
        return;
      }
      // "On" is already pending with only setpoints after it: a second "on" adds nothing.
      if (start == reg::OUTPUT && r.values == values)
        return;
      break;
    }
    can_merge = can_merge && !write_order_matters(r.start, r.values.size(), start, values.size());
    only_setpoints = only_setpoints && (r.start == reg::V_SET || r.start == reg::I_SET);
  }
  if (this->queue_.size() >= MAX_QUEUE) {
    ESP_LOGW(TAG, "Request queue full, dropping write to register %u", start);
    return;
  }
  // Insert after other writes (keeps their order) but ahead of all polls.
  size_t pos = first;
  while (pos < this->queue_.size() && this->queue_[pos].kind == RequestKind::WRITE)
    pos++;
  Request r{RequestKind::WRITE, fc, start, uint16_t(values.size()), std::move(values)};
  this->queue_.insert(this->queue_.begin() + pos, std::move(r));
}

void Riden::recall_preset(uint8_t n) {
  const auto writes = recall_writes(this->regs_, this->valid_, n);
  if (writes.empty())
    ESP_LOGW(TAG, "M0 has not been read yet, not recalled");
  for (const auto &w : writes) {
    if (w.values.size() == 1) {
      this->write_register(w.reg, w.values[0]);
    } else {
      this->write_registers(w.reg, w.values);
    }
  }
}

void Riden::write_register(uint16_t reg, uint16_t value) { this->enqueue_write_(reg, {value}); }

void Riden::write_registers(uint16_t start, const std::vector<uint16_t> &values) {
  if (values.empty())
    return;
  this->enqueue_write_(start, values);
}

bool Riden::write_scaled(uint16_t reg, Scale scale, float value) {
  uint16_t raw;
  if (!this->encode(scale, value, raw)) {
    ESP_LOGW(TAG, "Model not detected yet, cannot write register %u", reg);
    return false;
  }
  ESP_LOGD(TAG, "Setting register %u to %.4f (raw %u)", reg, value, raw);
  this->write_register(reg, raw);
  return true;
}

bool Riden::write_protection(bool current, float value) {
  const Scale scale = current ? Scale::CURRENT : Scale::VOLTAGE;
  const uint16_t m0 = current ? reg::OCP : reg::OVP;
  const uint16_t active = this->active_protection_register(current);
  if (!this->write_scaled(m0, scale, value))
    return false;
  if (active != m0)
    this->write_scaled(active, scale, value);
  return true;
}

void Riden::sync_clock() {
#ifdef USE_TIME
  if (this->setup_mode_) {
    this->clock_sync_pending_ = true;  // a write: runs once setup mode has ended
    return;
  }
  if (this->time_ == nullptr) {
    ESP_LOGW(TAG, "Clock sync requested but no time_id is configured");
    return;
  }
  if (!this->online_ || !this->model_detected_) {
    this->clock_sync_pending_ = true;  // retry once connected
    return;
  }
  ESPTime now = this->time_->now();
  if (!now.is_valid()) {
    this->clock_sync_pending_ = true;
    return;
  }
  this->clock_sync_pending_ = false;
  ESP_LOGI(TAG, "Setting PSU clock to %04u-%02u-%02u %02u:%02u:%02u", now.year, now.month, now.day_of_month, now.hour,
           now.minute, now.second);
  this->write_registers(reg::YEAR, {now.year, now.month, now.day_of_month, now.hour, now.minute, now.second});
#else
  ESP_LOGW(TAG, "Clock sync requested but no time component is configured");
#endif
}

// ---------------------------------------------------------------------------
// Transport
// ---------------------------------------------------------------------------

void Riden::send_(Request &request) {
  // Drop anything stale (late replies, noise) before a new transaction.
  uint8_t discard;
  while (this->available())
    this->read_byte(&discard);

  std::vector<uint8_t> frame;
  if (request.function == FC_READ_HOLDING) {
    frame = build_read(this->address_, request.start, request.count);
  } else if (request.function == FC_WRITE_SINGLE) {
    frame = build_write_single(this->address_, request.start, request.values[0]);
  } else {
    frame = build_write_multiple(this->address_, request.start, request.values);
  }
#if ESPHOME_LOG_LEVEL >= ESPHOME_LOG_LEVEL_VERY_VERBOSE
  char hex[format_hex_pretty_size(MAX_RX)];
  ESP_LOGVV(TAG, "TX: %s", format_hex_pretty_to(hex, frame.data(), std::min(frame.size(), MAX_RX)));
#endif
  this->write_array(frame);
  this->flush();

  request.attempts++;
  this->rx_.clear();
  this->busy_ = true;
  this->sent_at_ = millis();
}

void Riden::loop() {
  const uint32_t now = millis();
#if defined(USE_WIFI) && defined(USE_WIFI_AP)
  // The setup hotspot is up, or the dongle still waits for its password.
  if (now - this->last_setup_poll_ >= 1000) {
    this->last_setup_poll_ = now;
    auto *wifi = wifi::global_wifi_component;
    if (wifi != nullptr) {
      const auto ap = wifi->get_ap();
      const bool setup =
          this->password_missing_ ||
          (wifi->is_ap_active() && hotspot_password_public(ap.get_password().c_str(), ap.get_password().size()));
      if (setup != this->setup_mode_)
        this->set_setup_mode(setup);
    }
  }
#endif

  if (!this->busy_) {
    if (!this->queue_.empty() && now - this->last_done_ >= this->turnaround_time_)
      this->send_(this->queue_.front());
    return;
  }

  // Waiting for a response.
  while (this->available()) {
    uint8_t byte;
    this->read_byte(&byte);
    if (this->rx_.size() < MAX_RX)
      this->rx_.push_back(byte);
  }

  const Request &request = this->queue_.front();
  uint8_t exception = 0;
  ParseResult result = parse_response(this->rx_, this->address_, request.function, request.start, request.count,
                                      this->rx_values_, exception);
  switch (result) {
    case ParseResult::OK:
#if ESPHOME_LOG_LEVEL >= ESPHOME_LOG_LEVEL_VERY_VERBOSE
    {
      char hex[format_hex_pretty_size(MAX_RX)];
      ESP_LOGVV(TAG, "RX: %s", format_hex_pretty_to(hex, this->rx_.data(), this->rx_.size()));
    }
#endif
      this->finish_success_(this->rx_values_);
      break;
    case ParseResult::INCOMPLETE:
      if (now - this->sent_at_ >= this->response_timeout_)
        this->finish_failure_(this->rx_.empty() ? "no response" : "incomplete response");
      break;
    case ParseResult::EXCEPTION: {
      ESP_LOGW(TAG, "Modbus exception 0x%02X for register %u", exception, request.start);
      this->finish_failure_("exception");
      break;
    }
    case ParseResult::BAD_CRC:
      this->finish_failure_("CRC error");
      break;
    case ParseResult::MISMATCH:
      this->finish_failure_("unexpected response");
      break;
  }
}

void Riden::finish_success_(const std::vector<uint16_t> &values) {
  this->busy_ = false;
  this->last_done_ = millis();
  this->consecutive_failures_ = 0;
  this->outage_reported_ = false;
  Request done = std::move(this->queue_.front());
  this->queue_.pop_front();

  {
    LockGuard guard(this->state_mutex_);
    this->requests_ok_++;
    const float rtt = float(this->last_done_ - this->sent_at_);
    this->response_ms_ = this->response_ms_ == 0 ? rtt : this->response_ms_ * 0.9f + rtt * 0.1f;
    // For a write the PSU accepted, reflect the written values right away.
    const std::vector<uint16_t> &data = done.kind == RequestKind::WRITE ? done.values : values;
    for (size_t i = 0; i < data.size(); i++) {
      uint16_t reg = done.start + i;
      if (reg < REGISTER_CACHE_SIZE) {
        this->regs_[reg] = data[i];
        this->valid_[reg] = true;
      }
    }
    this->apply_preset_(done);
  }

  if (done.kind == RequestKind::WRITE) {
    this->notify_listeners_();
    // Values like output current/CV-CC change as a consequence: refresh soon.
    this->enqueue_poll_(RequestKind::STATUS);
    if (done.start >= BLOCK_CONFIG_START)
      this->enqueue_poll_(RequestKind::CONFIG);
    if (this->poll_presets_ && done.start + done.values.size() > BLOCK_PRESET_A_START) {
      this->enqueue_poll_(RequestKind::PRESET_A);
      this->enqueue_poll_(RequestKind::PRESET_B);
    }
    return;
  }

  this->set_online_(true);

  switch (done.kind) {
    case RequestKind::INFO:
      this->handle_info_();
      break;
    case RequestKind::STATUS:
      this->handle_status_();
      break;
    case RequestKind::BATTERY:
      this->handle_battery_();
      break;
    default:
      break;
  }
  this->notify_listeners_();
}

// Call with state_mutex_ held.
void Riden::start_preset_check_() {
  this->preset_check_ = PRESET_CHECK_ALL;
  this->valid_[reg::PRESET] = false;
}

void Riden::poll_preset_check_() {
  for (RequestKind kind : {RequestKind::STATUS, RequestKind::CONFIG, RequestKind::PRESET_A, RequestKind::PRESET_B}) {
    if (this->preset_check_ & kind_bit(kind))
      this->enqueue_poll_(kind);
  }
}

// After an answer has been stored (state_mutex_ held): replaces what register 19 says by the preset
// that is really active.
void Riden::apply_preset_(const Request &done) {
  if (done.kind == RequestKind::WRITE) {
    if (done.start == reg::PRESET) {  // recalled by the dongle: that's certain
      this->preset_check_ = 0;
      this->preset_ = uint8_t(this->regs_[reg::PRESET]);
      this->preset_said_ = this->regs_[reg::PRESET];
    }
    return;
  }
  const bool status = done.kind == RequestKind::STATUS;
  const uint16_t said = this->regs_[reg::PRESET];
  if (this->preset_check_ != 0) {
    this->preset_check_ &= ~kind_bit(done.kind);
    if (status)
      this->preset_said_ = said;
    if (this->preset_check_ != 0) {
      this->valid_[reg::PRESET] = false;
      return;
    }
    this->regs_[reg::PRESET] = this->preset_said_;
    this->preset_ = infer_preset(this->regs_, this->valid_);
  } else if (!status) {
    return;
  } else if (said != this->preset_said_) {  // e.g. the PSU was off for a moment
    this->preset_said_ = said;
    this->preset_ = said <= NUM_PRESETS ? uint8_t(said) : PRESET_UNKNOWN;
  }
  this->valid_[reg::PRESET] = this->preset_ != PRESET_UNKNOWN;
  if (this->valid_[reg::PRESET])
    this->regs_[reg::PRESET] = this->preset_;
}

void Riden::finish_failure_(const char *reason) {
  this->busy_ = false;
  this->last_done_ = millis();
  {
    LockGuard guard(this->state_mutex_);
    this->requests_failed_++;
    if (this->consecutive_failures_ < 255)
      this->consecutive_failures_++;
    this->not_responding_ = this->consecutive_failures_ >= 2;
  }
  Request &request = this->queue_.front();
  if (this->rx_.empty()) {
    ESP_LOGD(TAG, "Request for register %u failed: %s", request.start, reason);
  } else {
    char hex[format_hex_pretty_size(MAX_RX)];
    ESP_LOGD(TAG, "Request for register %u failed: %s (RX: %s)", request.start, reason,
             format_hex_pretty_to(hex, this->rx_.data(), this->rx_.size()));
  }

  if (request.kind == RequestKind::WRITE && request.attempts < MAX_WRITE_ATTEMPTS) {
    // Leave it at the front of the queue to be retried.
  } else {
    if (request.kind == RequestKind::WRITE)
      ESP_LOGW(TAG, "Write to register %u failed after %u attempts: %s", request.start, request.attempts, reason);
    this->queue_.pop_front();
  }

  // Fires once per outage, including when the PSU never answered since boot. While the
  // keypad is released requests are minutes apart: one failed check is enough.
  if (!this->outage_reported_ && (this->consecutive_failures_ >= MAX_FAILURES || (this->paused_ && this->online_))) {
    this->outage_reported_ = true;
    ESP_LOGW(TAG, "Power supply not responding (check wiring, baud rate, address and that the PSU interface is TTL)");
    this->set_online_(false);
  }
}

void Riden::set_online_(bool online) {
  if (online) {
    LockGuard guard(this->state_mutex_);
    this->not_responding_ = false;
    if (this->online_)
      return;
    this->online_ = true;
    ESP_LOGI(TAG, "Power supply connected");
  } else {
    {
      LockGuard guard(this->state_mutex_);
      this->online_ = false;
      // Forget everything: the PSU may have been reconfigured or swapped.
      this->model_detected_ = false;
      for (bool &v : this->valid_)
        v = false;
      this->start_preset_check_();
    }
    this->queue_.clear();
    this->publish_unavailable_(this->paused_ ? this->paused_status_() : "Disconnected");
  }
  if (this->connected_ != nullptr)
    this->connected_->publish_state(online);
}

void Riden::publish_measurements_unavailable_() {
  // Publish fresh values as soon as readings come back.
  this->last_status_publish_ = 0;
  this->last_battery_publish_ = 0;
  for (auto *s : {this->output_voltage_, this->output_current_, this->output_power_, this->input_voltage_,
                  this->internal_temperature_, this->probe_temperature_, this->battery_voltage_, this->charge_, this->energy_}) {
    if (s != nullptr)
      s->publish_state(NAN);
  }
}

void Riden::publish_unavailable_(const char *status) {
  this->publish_measurements_unavailable_();
  if (this->status_ != nullptr)
    this->status_->publish_state(status);
}

#ifdef USE_OTA_STATE_LISTENER
void Riden::on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *comp) {
  if (state != ota::OTA_COMPLETED)
    return;
  // The device reboots right after this; save now rather than wait for the shutdown sync.
  uint32_t resume = this->paused_ ? OTA_RESUME_RELEASED : OTA_RESUME_REMOTE;
  this->ota_resume_pref_.save(&resume);
  global_preferences->sync();
  ESP_LOGI(TAG, "Firmware update done: remote control stays %s after the restart",
           this->paused_ ? "off (keypad released)" : "on");
}
#endif

void Riden::set_remote_control(bool enabled) {
  if (enabled != this->paused_)
    return;  // already in that mode
  if (enabled && this->setup_mode_) {
    ESP_LOGW(TAG, "Setup mode: remote control stays off until the dongle is set up (own password, network)");
    this->notify_listeners_();  // the Remote Control switch shows off again
    return;
  }
  {
    LockGuard guard(this->state_mutex_);
    this->paused_ = !enabled;
    this->start_preset_check_();  // whoever uses the keypad may recall a preset
  }
  if (!enabled) {
    ESP_LOGI(TAG, "Remote control paused: the PSU releases its keypad lock in a few seconds");
    this->last_check_ = std::max<uint32_t>(millis(), 1);  // known online now; first check one interval later
    // Drop pending requests; a transaction already in flight finishes normally.
    while (this->queue_.size() > (this->busy_ ? 1u : 0u))
      this->queue_.pop_back();
    this->publish_unavailable_(this->paused_status_());
  } else {
    ESP_LOGI(TAG, "Remote control resumed");
    this->consecutive_failures_ = 0;
    this->outage_reported_ = false;  // Status then goes from "Front panel" to "Disconnected"
    this->enqueue_poll_(this->model_detected_ ? RequestKind::STATUS : RequestKind::INFO);
    if (this->model_detected_) {
      this->enqueue_poll_(RequestKind::BATTERY);
      this->poll_preset_check_();
    }
  }
  this->notify_listeners_();
}

void Riden::set_password_missing(bool missing) {
  this->password_missing_ = missing;
  this->set_setup_mode(missing);  // loop() keeps it on or off, with the hotspot's state
}

void Riden::set_setup_mode(bool active) {
  if (active == this->setup_mode_)
    return;
  if (active) {
    this->remote_before_setup_ = !this->paused_;
    if (!this->paused_)
      this->set_remote_control(false);
    {
      LockGuard guard(this->state_mutex_);
      this->setup_mode_ = true;
    }
    this->last_check_ = std::max<uint32_t>(millis(), 1);
    ESP_LOGW(TAG, "Setup mode (%s): no PSU access; keypad released, PSU checked every %" PRIu32 " s",
             this->password_missing_ ? "no password set yet" : "hotspot with the public password",
             this->setup_check_s_);
    if (this->status_ != nullptr)
      this->status_->publish_state(this->paused_status_());
  } else {
    {
      LockGuard guard(this->state_mutex_);
      this->setup_mode_ = false;
    }
    ESP_LOGI(TAG, "Setup mode ended: remote control %s, as before", this->remote_before_setup_ ? "on" : "off");
    if (this->remote_before_setup_) {
      this->set_remote_control(true);
    } else if (this->status_ != nullptr) {
      this->status_->publish_state(this->paused_status_());
    }
  }
  this->notify_listeners_();
}

// ---------------------------------------------------------------------------
// Decoding
// ---------------------------------------------------------------------------

float Riden::decode(Scale scale, uint16_t raw) const {
  switch (scale) {
    case Scale::VOLTAGE:
      return raw / this->model_.v_div;
    case Scale::CURRENT:
      return raw / current_divisor(this->model_, this->regs_[reg::CURRENT_RANGE]);
    default:
      return raw;
  }
}

bool Riden::encode(Scale scale, float value, uint16_t &raw) const {
  switch (scale) {
    case Scale::VOLTAGE:
      if (!this->model_detected_)
        return false;
      raw = encode_scaled(value, this->model_.v_div);
      return true;
    case Scale::CURRENT:
      if (!this->model_detected_)
        return false;
      raw = encode_scaled(value, current_divisor(this->model_, this->regs_[reg::CURRENT_RANGE]));
      return true;
    default:
      raw = encode_scaled(value, 1.0f);
      return true;
  }
}

void Riden::handle_info_() {
  const uint16_t id = this->regs_[reg::MODEL_ID];
  const bool first = !this->model_detected_;  // not a repeated check with the keypad released
  {
    LockGuard guard(this->state_mutex_);
    this->model_ = model_from_id(id);
    this->model_detected_ = true;
  }
  this->update_count_ = 0;
  if (this->model_.known && id != this->stored_model_id_) {
    // A first or different PSU: remember it, and let entities adapt their limits (Home
    // Assistant reads number limits when it connects, so it sees them after a restart).
    ESP_LOGI(TAG, "New PSU model %s (id %u): stored", this->model_.name, id);
    this->stored_model_id_ = id;
    uint32_t stored = id;
    this->model_pref_.save(&stored);
    global_preferences->sync();
    this->notify_model_(this->model_);
  }
  if (first && this->model_.known) {
    ESP_LOGI(TAG, "Detected %s (id %u)", this->model_.name, id);
  } else if (first) {
    ESP_LOGW(TAG, "Unknown model id %u, assuming 0.01 V / 0.01 A resolution", id);
  }

  // Publish only on change: while the keypad is released this runs once per check.
  auto publish_text = [](text_sensor::TextSensor *s, const char *value) {
    if (s != nullptr && (!s->has_state() || s->state != value))
      s->publish_state(value);
  };
  char buf[24];
  if (this->model_.known) {
    publish_text(this->model_text_, this->model_.name);
  } else {
    snprintf(buf, sizeof(buf), "Unknown (%u)", id);
    publish_text(this->model_text_, buf);
  }
  const uint16_t fw = this->regs_[reg::FIRMWARE];
  if (this->model_.known && fw != 0 && fw != this->stored_firmware_) {
    this->stored_firmware_ = fw;
    this->firmware_pref_.save(&fw);
    global_preferences->sync();
  }
  snprintf(buf, sizeof(buf), "%u.%02u", fw / 100, fw % 100);
  publish_text(this->firmware_version_, buf);
  const uint32_t serial = combine32(this->regs_[reg::SERIAL_HI], this->regs_[reg::SERIAL_LO]);
  snprintf(buf, sizeof(buf), "%08" PRIu32, serial);
  publish_text(this->serial_number_, buf);

  if (this->paused_) {
    // A check while the keypad is released: nothing more. The clock sync is a write, which
    // would resume remote control; it runs once remote control is back on.
#ifdef USE_TIME
    if (this->time_ != nullptr)
      this->clock_sync_pending_ = true;
#endif
    return;
  }
  // Fetch everything else immediately instead of waiting for the next update.
  this->enqueue_poll_(RequestKind::STATUS);
  this->enqueue_poll_(RequestKind::BATTERY);
  this->enqueue_poll_(RequestKind::CONFIG);
#ifdef USE_TIME
  // (Re)connected: set the PSU clock (deferred until the time source is valid).
  if (this->time_ != nullptr)
    this->sync_clock();
#endif
}

void Riden::handle_status_() {
  if (this->paused_)
    return;  // a request finished after pausing; keep entities unavailable
  const auto &r = this->regs_;
  const bool output_on = r[reg::OUTPUT] != 0;
  const uint16_t protection = r[reg::PROTECTION];
  const bool cc = r[reg::CV_CC] == 1;

  // Measurements are rate-limited for Home Assistant; the state flags below only
  // publish on change, so they stay immediate.
  if (this->sensors_due_(this->last_status_publish_)) {
    if (this->output_voltage_ != nullptr)
      this->output_voltage_->publish_state(this->decode(Scale::VOLTAGE, r[reg::V_OUT]));
    if (this->output_current_ != nullptr)
      this->output_current_->publish_state(this->decode(Scale::CURRENT, r[reg::I_OUT]));
    if (this->output_power_ != nullptr)
      this->output_power_->publish_state(combine32(r[reg::P_OUT_HI], r[reg::P_OUT_LO]) / this->model_.p_div);
    if (this->input_voltage_ != nullptr)
      this->input_voltage_->publish_state(r[reg::V_IN] / this->model_.v_in_div);
    if (this->internal_temperature_ != nullptr)
      this->internal_temperature_->publish_state(decode_temperature(r[reg::TEMP_INT_SIGN], r[reg::TEMP_INT_VALUE]));
  }

  if (this->constant_current_ != nullptr)
    this->constant_current_->publish_state(output_on && cc);
  if (this->ovp_tripped_ != nullptr)
    this->ovp_tripped_->publish_state(protection == 1);
  if (this->ocp_tripped_ != nullptr)
    this->ocp_tripped_->publish_state(protection == 2);
  if (this->keypad_locked_ != nullptr)
    this->keypad_locked_->publish_state(r[reg::KEYPAD_LOCK] != 0);

  if (this->status_ != nullptr) {
    const char *status;
    if (protection == 1) {
      status = "OVP";
    } else if (protection == 2) {
      status = "OCP";
    } else if (!output_on) {
      status = "Off";
    } else {
      status = cc ? "CC" : "CV";
    }
    if (!this->status_->has_state() || this->status_->state != status)
      this->status_->publish_state(status);
  }
}

void Riden::handle_battery_() {
  if (this->paused_)
    return;
  const auto &r = this->regs_;
  if (this->battery_mode_ != nullptr)
    this->battery_mode_->publish_state(r[reg::BATTERY_MODE] != 0);
  if (!this->sensors_due_(this->last_battery_publish_))
    return;
  if (this->battery_voltage_ != nullptr)
    this->battery_voltage_->publish_state(this->decode(Scale::VOLTAGE, r[reg::V_BAT]));
  if (this->probe_temperature_ != nullptr) {
    float t = decode_temperature(r[reg::TEMP_EXT_SIGN], r[reg::TEMP_EXT_VALUE]);
    this->probe_temperature_->publish_state(temperature_valid(t) ? t : NAN);  // NAN: no probe connected
  }
  if (this->charge_ != nullptr)
    this->charge_->publish_state(combine32(r[reg::AH_HI], r[reg::AH_LO]) / 1000.0f);
  if (this->energy_ != nullptr)
    this->energy_->publish_state(combine32(r[reg::WH_HI], r[reg::WH_LO]) / 1000.0f);
}

void Riden::snapshot(Snapshot &out) {
  LockGuard guard(this->state_mutex_);
  out.online = this->online_;
  out.model_detected = this->model_detected_;
  out.paused = this->paused_;
  out.not_responding = this->is_not_responding();
  out.setup_mode = this->setup_mode_;
  out.model = this->model_;
  memcpy(out.regs, this->regs_, sizeof(out.regs));
  memcpy(out.valid, this->valid_, sizeof(out.valid));
  out.address = this->address_;
  out.baud_rate = this->parent_->get_baud_rate();
  out.link_overridden = this->link_overridden_;
  out.update_interval_ms = this->get_update_interval();
  out.default_interval_ms = this->yaml_update_interval_;
  out.interval_overridden = this->interval_overridden_;
  out.response_ms = this->response_ms_;
  out.ha_report_s = this->ha_report_s_;
  out.released_check_s = this->released_check_s_;
  out.requests_ok = this->requests_ok_;
  out.requests_failed = this->requests_failed_;
}

void Riden::apply_link_(uint8_t address, uint32_t baud_rate) {
  {
    LockGuard guard(this->state_mutex_);
    this->address_ = address;
    this->not_responding_ = false;  // not asked with these settings yet
    this->parent_->set_baud_rate(baud_rate);
  }
#if defined(USE_ESP32) || defined(USE_ESP8266)
  this->parent_->load_settings(false);
#endif
}

void Riden::set_link_settings(uint8_t address, uint32_t baud_rate) {
  ESP_LOGI(TAG, "Changing link to address %u, %" PRIu32 " baud", address, baud_rate);
  // Abandon any transaction in flight; it was addressed with the old settings.
  this->busy_ = false;
  this->queue_.clear();
  this->apply_link_(address, baud_rate);
  LinkSettings settings{address, baud_rate};
  this->link_pref_.save(&settings);
  global_preferences->sync();
  {
    LockGuard guard(this->state_mutex_);
    this->link_overridden_ = address != this->yaml_address_ || baud_rate != this->yaml_baud_rate_;
  }
  // Start over: detect the model with the new settings.
  this->consecutive_failures_ = 0;
  this->outage_reported_ = false;
  this->last_check_ = 0;  // keypad released with a check on: check right away
  this->set_online_(false);
}

void Riden::reset_link_settings() {
  this->set_link_settings(this->yaml_address_, this->yaml_baud_rate_);
  this->set_poll_interval(this->yaml_update_interval_);
}

void Riden::apply_poll_interval_(uint32_t ms) {
  {
    LockGuard guard(this->state_mutex_);
    this->set_update_interval(ms);
    this->interval_overridden_ = ms != this->yaml_update_interval_;
  }
  this->start_poller();  // replaces the running interval
}

void Riden::set_poll_interval(uint32_t ms) {
  ms = std::max(POLL_INTERVAL_MIN_MS, std::min(POLL_INTERVAL_MAX_MS, ms));
  ESP_LOGI(TAG, "Poll interval: %" PRIu32 " ms", ms);
  this->apply_poll_interval_(ms);
  this->poll_pref_.save(&ms);
  global_preferences->sync();
}

void Riden::set_ha_report_interval(uint32_t seconds) {
  const int index = ha_report_index(seconds);
  if (index < 0)
    return;
  ESP_LOGI(TAG, "Home Assistant reporting: %s", HA_REPORT_LABELS[index]);
  {
    LockGuard guard(this->state_mutex_);
    this->ha_report_s_ = seconds;
  }
  this->ha_report_pref_.save(&seconds);
  global_preferences->sync();
  if (seconds == 0) {
    // Off: don't leave the last values standing in Home Assistant.
    this->publish_measurements_unavailable_();
  } else {
    // Report with the new interval from the next poll on.
    this->last_status_publish_ = 0;
    this->last_battery_publish_ = 0;
  }
  this->notify_listeners_();
}

void Riden::set_released_check(uint32_t seconds) {
  const int index = released_check_index(seconds);
  if (index < 0)
    return;
  ESP_LOGI(TAG, "Check while the keypad is released: %s", RELEASED_CHECK_LABELS[index]);
  {
    LockGuard guard(this->state_mutex_);
    this->released_check_s_ = seconds;
  }
  this->last_check_ = 0;  // turned on: check right away
  this->released_check_pref_.save(&seconds);
  global_preferences->sync();
  this->notify_listeners_();
}

// True when the rate-limited sensors should publish now (and records the time).
bool Riden::sensors_due_(uint32_t &last_publish) {
  if (this->ha_report_s_ == 0)
    return false;  // reporting off
  const uint32_t now = millis();
  const uint32_t interval = this->ha_report_s_ * 1000;
  // Half a poll of slack: with 250 ms polls and a 1 s interval, publish every 1 s, not every 1.25 s.
  const uint32_t slack = std::min(this->get_update_interval(), interval) / 2;
  if (last_publish != 0 && now - last_publish + slack < interval)
    return false;
  last_publish = now != 0 ? now : 1;
  return true;
}

void Riden::notify_model_(const ModelInfo &model) {
  for (auto *l : this->listeners_)
    l->on_riden_model(model);
}

void Riden::notify_listeners_() {
  for (auto *l : this->listeners_)
    l->on_riden_update();
}

}  // namespace riden
}  // namespace esphome
