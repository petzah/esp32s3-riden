#pragma once

#include <deque>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif
#ifdef USE_OTA_STATE_LISTENER
#include "esphome/components/ota/ota_backend.h"
#endif

#include "riden_protocol.h"

namespace esphome {
namespace riden {

// How a register value maps to a physical value.
enum class Scale : uint8_t {
  RAW = 0,      // value as-is
  VOLTAGE = 1,  // model voltage divisor
  CURRENT = 2,  // model current divisor (range-aware)
};

// Implemented by the number/switch/select entities; called after register
// values change so they can publish fresh state.
class RidenListener {
 public:
  virtual void on_riden_update() = 0;
  // The PSU model is known: at boot (remembered from the last detection) or newly detected.
  virtual void on_riden_model(const ModelInfo &model) {}
};

class Riden : public PollingComponent,
              public uart::UARTDevice
#ifdef USE_OTA_STATE_LISTENER
    ,
              public ota::OTAGlobalStateListener
#endif
{
 public:
  void setup() override;
  void loop() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // ---- configuration ----
  void set_address(uint8_t address) { this->address_ = address; }
  void set_response_timeout(uint32_t ms) { this->response_timeout_ = ms; }
  void set_turnaround_time(uint32_t ms) { this->turnaround_time_ = ms; }
  void set_config_poll_divider(uint16_t n) { this->config_poll_divider_ = n ? n : 1; }
  // Default Home Assistant reporting interval in seconds (0 = off); see HA_REPORT_SECONDS.
  void set_ha_report_default(uint32_t seconds) { this->ha_report_s_ = seconds; }
  // Default check interval while the keypad is released (0 = off); see RELEASED_CHECK_SECONDS.
  void set_released_check_default(uint32_t seconds) { this->released_check_s_ = seconds; }
  // Also poll the stored presets M1..M9 (used by the web UI).
  void set_poll_presets(bool poll) { this->poll_presets_ = poll; }
#ifdef USE_TIME
  void set_time(time::RealTimeClock *time) { this->time_ = time; }
#endif
  void add_listener(RidenListener *listener) { this->listeners_.push_back(listener); }

  // Sensors
  void set_output_voltage_sensor(sensor::Sensor *s) { this->output_voltage_ = s; }
  void set_output_current_sensor(sensor::Sensor *s) { this->output_current_ = s; }
  void set_output_power_sensor(sensor::Sensor *s) { this->output_power_ = s; }
  void set_input_voltage_sensor(sensor::Sensor *s) { this->input_voltage_ = s; }
  void set_internal_temperature_sensor(sensor::Sensor *s) { this->internal_temperature_ = s; }
  void set_probe_temperature_sensor(sensor::Sensor *s) { this->probe_temperature_ = s; }
  void set_battery_voltage_sensor(sensor::Sensor *s) { this->battery_voltage_ = s; }
  void set_charge_sensor(sensor::Sensor *s) { this->charge_ = s; }
  void set_energy_sensor(sensor::Sensor *s) { this->energy_ = s; }
  // Binary sensors
  void set_connected_binary_sensor(binary_sensor::BinarySensor *s) { this->connected_ = s; }
  void set_constant_current_binary_sensor(binary_sensor::BinarySensor *s) { this->constant_current_ = s; }
  void set_over_voltage_protection_binary_sensor(binary_sensor::BinarySensor *s) { this->ovp_tripped_ = s; }
  void set_over_current_protection_binary_sensor(binary_sensor::BinarySensor *s) { this->ocp_tripped_ = s; }
  void set_keypad_locked_binary_sensor(binary_sensor::BinarySensor *s) { this->keypad_locked_ = s; }
  void set_battery_mode_binary_sensor(binary_sensor::BinarySensor *s) { this->battery_mode_ = s; }
  // Text sensors
  void set_model_text_sensor(text_sensor::TextSensor *s) { this->model_text_ = s; }
  void set_firmware_version_text_sensor(text_sensor::TextSensor *s) { this->firmware_version_ = s; }
  void set_serial_number_text_sensor(text_sensor::TextSensor *s) { this->serial_number_ = s; }
  void set_status_text_sensor(text_sensor::TextSensor *s) { this->status_ = s; }

  // ---- API used by entities ----
  bool is_online() const { return this->online_; }
  // The PSU was asked and doesn't answer. Not known (false) while the keypad is released without checks.
  bool is_not_responding() const {
    return this->not_responding_ && !this->online_ &&
           (!this->paused_ || this->setup_mode_ || this->released_check_s_ != 0);
  }
  bool is_model_detected() const { return this->model_detected_; }
  // The PSU seen last, also while it isn't being read; "unknown" before the first one.
  ModelInfo last_model() const { return model_from_id(this->stored_model_id_); }
  // Its firmware version times 100 (147: "1.47"), 0 before the first one.
  uint16_t last_firmware() const { return this->stored_firmware_; }
  // True once the register has been read from (or written to) the PSU.
  bool has_register(uint16_t reg) const { return reg < REGISTER_CACHE_SIZE && this->valid_[reg]; }
  uint16_t get_register(uint16_t reg) const { return reg < REGISTER_CACHE_SIZE ? this->regs_[reg] : 0; }
  float decode(Scale scale, uint16_t raw) const;
  bool encode(Scale scale, float value, uint16_t &raw) const;

  // Queue a register write. Writes are sent before any pending poll.
  void write_register(uint16_t reg, uint16_t value);
  void write_registers(uint16_t start, const std::vector<uint16_t> &values);
  // Make preset n (0..9, 0 = M0, the manual setting) active.
  void recall_preset(uint8_t n);
  // Write a physical value (V, A, raw) using the detected model scaling.
  bool write_scaled(uint16_t reg, Scale scale, float value);
  // Register holding the OVP (false) / OCP (true) limit in force (see active_protection_register).
  uint16_t active_protection_register(bool current) const {
    return riden::active_protection_register(this->regs_, this->valid_, current);
  }
  // Change the OVP (false) / OCP (true) limit in force: writes 82/83, which take effect at once,
  // and with a preset Mn recalled also Mn's copy, so it reads back right and a later recall of
  // Mn doesn't bring the old limit back.
  bool write_protection(bool current, float value);
  // Push the current time to the PSU clock (requires a time source).
  void sync_clock();

  // Pause (false) or resume (true) all communication with the PSU. The stock Riden
  // firmware locks the front-panel keypad while it is being polled and releases it a
  // few seconds after the last request, so pausing is how the keypad gets unlocked.
  // Any register write resumes remote control.
  void set_remote_control(bool enabled);
  // Mode after boot (config only; not stored): false = keypad released, silent until resumed.
  void set_remote_control_on_boot(bool enabled) { this->paused_ = !enabled; }
#ifdef USE_OTA_STATE_LISTENER
  // A completed firmware update stores the current remote control mode so the
  // reboot that follows keeps it instead of applying remote_control_on_boot.
  void on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *comp) override;
#endif
  bool is_remote_control() const { return !this->paused_; }

  // Setup mode: the dongle's hotspot is up with the public password (SETUP_HOTSPOT_PASSWORD). Then
  // nothing reaches the PSU: the keypad is released and the PSU only checked every setup_check_s,
  // and every write, clock sync and remote control resume is refused. Ending it restores the remote
  // control mode from before. Detected from WiFi once a second; public for tests.
  void set_setup_mode(bool active);
  bool is_setup_mode() const { return this->setup_mode_; }
  // A new dongle whose owner hasn't chosen a password yet (riden_web: require_password): setup mode
  // too, also on a network.
  void set_password_missing(bool missing);
  bool is_password_missing() const { return this->password_missing_; }
  void set_setup_check_interval(uint32_t seconds) { this->setup_check_s_ = seconds != 0 ? seconds : 1; }

  // Thread-safe copy of the current state (for the web UI, which runs in the HTTP task).
  void snapshot(Snapshot &out);

  // Change the Modbus address / baud rate at runtime (stored across reboots).
  void set_link_settings(uint8_t address, uint32_t baud_rate);
  // Change how often the PSU is polled (stored across reboots).
  void set_poll_interval(uint32_t ms);
  // Forget stored link settings and poll interval and return to the YAML values.
  void reset_link_settings();
  // How often measurements go to Home Assistant (seconds, one of HA_REPORT_SECONDS;
  // 0 = off). Polling may be faster. Stored across reboots.
  void set_ha_report_interval(uint32_t seconds);
  uint32_t get_ha_report_interval() const { return this->ha_report_s_; }
  // While the keypad is released, read the PSU once per interval to see whether it answers
  // (seconds, one of RELEASED_CHECK_SECONDS; 0 = off; stored across reboots).
  void set_released_check(uint32_t seconds);
  // The active preset can't be told (register 19 then reads as not valid; see infer_preset).
  bool is_preset_unknown() const { return this->preset_check_ == 0 && this->preset_ == PRESET_UNKNOWN; }
  uint32_t get_released_check() const { return this->released_check_s_; }

 protected:
  enum class RequestKind : uint8_t { INFO, STATUS, BATTERY, CONFIG, PRESET_A, PRESET_B, WRITE };
  struct LinkSettings {
    uint8_t address;
    uint32_t baud_rate;
  };
  struct Request {
    RequestKind kind;
    uint8_t function;
    uint16_t start;
    uint16_t count;
    std::vector<uint16_t> values;  // for writes
    uint8_t attempts{0};
  };

  void enqueue_poll_(RequestKind kind);
  void enqueue_write_(uint16_t start, std::vector<uint16_t> values);
  void send_(Request &request);
  void finish_success_(const std::vector<uint16_t> &values);
  void finish_failure_(const char *reason);
  void set_online_(bool online);
  void handle_info_();
  void handle_status_();
  void handle_battery_();
  void notify_listeners_();
  void notify_model_(const ModelInfo &model);
  void publish_unavailable_(const char *status);
  void apply_link_(uint8_t address, uint32_t baud_rate);
  void apply_poll_interval_(uint32_t ms);
  bool sensors_due_(uint32_t &last_publish);
  void publish_measurements_unavailable_();

  // config
  uint8_t address_{1};
  uint32_t response_timeout_{500};
  uint32_t turnaround_time_{20};
  uint16_t config_poll_divider_{10};
  bool poll_presets_{false};
  uint8_t yaml_address_{1};
  uint32_t yaml_baud_rate_{0};
  bool link_overridden_{false};
  ESPPreferenceObject link_pref_;
  ESPPreferenceObject poll_pref_;
  uint32_t yaml_update_interval_{0};
  bool interval_overridden_{false};
  uint32_t ha_report_s_{60};  // 0 = off
  ESPPreferenceObject ha_report_pref_;
  uint32_t released_check_s_{0};  // 0 = off
  uint32_t last_check_{0};        // millis() of the last check while released; 0 = due now
  ESPPreferenceObject released_check_pref_;
  // Model id of the last detected PSU, so entity limits fit it from boot on.
  uint32_t stored_model_id_{0};
  uint16_t stored_firmware_{0};
  ESPPreferenceObject firmware_pref_;
  ESPPreferenceObject model_pref_;
  ESPPreferenceObject ota_resume_pref_;  // remote control mode across a firmware update
  uint32_t last_status_publish_{0};   // 0: publish on the next poll
  uint32_t last_battery_publish_{0};
#ifdef USE_TIME
  time::RealTimeClock *time_{nullptr};
#endif

  // transport state
  std::deque<Request> queue_;
  bool busy_{false};
  uint32_t sent_at_{0};
  uint32_t last_done_{0};
  std::vector<uint8_t> rx_;
  std::vector<uint16_t> rx_values_;
  uint8_t consecutive_failures_{0};
  bool outage_reported_{false};  // "not responding" was logged and published for this outage
  uint32_t update_count_{0};
  uint32_t requests_ok_{0};
  uint32_t requests_failed_{0};
  float response_ms_{0};  // exponential moving average of the round-trip time
  // Guards the state below against concurrent snapshot() calls from the HTTP task.
  Mutex state_mutex_;

  // device state
  bool online_{false};
  bool model_detected_{false};
  bool not_responding_{false};  // the last two requests or more got no answer
  bool paused_{false};
  bool setup_mode_{false};
  bool password_missing_{false};
  bool remote_before_setup_{false};
  uint32_t setup_check_s_{60};
  uint32_t last_setup_poll_{0};
  const char *paused_status_() const { return this->setup_mode_ ? "Setup mode" : "Front panel"; }
  bool clock_sync_pending_{false};
  // The keypad could have been used: the active preset is worked out again once these blocks have
  // been read (a bit for each RequestKind; 0 = done). Until then register 19 counts as not read.
  static constexpr uint8_t kind_bit(RequestKind kind) { return uint8_t(1u << uint8_t(kind)); }
  static constexpr uint8_t PRESET_CHECK_ALL =
      1u << uint8_t(RequestKind::STATUS) | 1u << uint8_t(RequestKind::CONFIG) |
      1u << uint8_t(RequestKind::PRESET_A) | 1u << uint8_t(RequestKind::PRESET_B);
  uint8_t preset_check_{PRESET_CHECK_ALL};
  uint8_t preset_{0};         // the result, valid as long as
  uint16_t preset_said_{0};   // register 19 still says this
  void start_preset_check_();
  void apply_preset_(const Request &done);
  void poll_preset_check_();
  ModelInfo model_{model_from_id(0)};
  uint16_t regs_[REGISTER_CACHE_SIZE]{};
  bool valid_[REGISTER_CACHE_SIZE]{};

  std::vector<RidenListener *> listeners_;

  sensor::Sensor *output_voltage_{nullptr};
  sensor::Sensor *output_current_{nullptr};
  sensor::Sensor *output_power_{nullptr};
  sensor::Sensor *input_voltage_{nullptr};
  sensor::Sensor *internal_temperature_{nullptr};
  sensor::Sensor *probe_temperature_{nullptr};
  sensor::Sensor *battery_voltage_{nullptr};
  sensor::Sensor *charge_{nullptr};
  sensor::Sensor *energy_{nullptr};
  binary_sensor::BinarySensor *connected_{nullptr};
  binary_sensor::BinarySensor *constant_current_{nullptr};
  binary_sensor::BinarySensor *ovp_tripped_{nullptr};
  binary_sensor::BinarySensor *ocp_tripped_{nullptr};
  binary_sensor::BinarySensor *keypad_locked_{nullptr};
  binary_sensor::BinarySensor *battery_mode_{nullptr};
  text_sensor::TextSensor *model_text_{nullptr};
  text_sensor::TextSensor *firmware_version_{nullptr};
  text_sensor::TextSensor *serial_number_{nullptr};
  text_sensor::TextSensor *status_{nullptr};
};

}  // namespace riden
}  // namespace esphome
