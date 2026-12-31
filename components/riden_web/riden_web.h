#pragma once

#include <functional>
#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/riden/riden.h"
#ifdef USE_UPDATE
#include "esphome/components/update/update_entity.h"
#endif
#ifdef USE_RIDEN_WEB_TEMPERATURE
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_OTA_STATE_LISTENER
#include "esphome/components/ota/ota_backend.h"
#endif

#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#include "firmware_upload.h"
#include "history.h"
#include "https_server.h"
#include "ip_settings.h"
#include "log_buffer.h"
#include "riden_api_v1.h"
#include "riden_llms.h"
#include "riden_mcp.h"
#include "riden_web_api.h"
#include "status_led.h"
#include "update_server.h"

namespace esphome {
namespace riden_web {

// Request bodies above this size are refused (413); MCP and API requests are far smaller.
static const size_t MAX_BODY_SIZE = 8192;

struct HttpRequest {
  enum Method : uint8_t { GET, POST, OTHER };
  Method method{GET};
  std::string prefix;  // the matched prefix (the configured path or the /psu alias)
  std::string sub;     // the rest of the path
  ParamGetter params;  // query and form parameters
  // A request header, "" if absent (names are case-insensitive).
  std::function<std::string(const char *name)> header;
  std::string body;  // a JSON (or other non-form) body
  bool body_too_large{false};
  bool secure{false};               // it came over HTTPS
  const void *connection{nullptr};  // which server it came from (for firmware uploads)
};

struct HttpResponse {
  int status{200};
  const char *content_type{"application/json"};
  std::string body;
  const uint8_t *static_data{nullptr};  // pre-gzipped page
  size_t static_size{0};
  std::string location;  // set for redirects
  const char *allow{nullptr};  // Allow header (405 responses)
  std::string link;            // Link header
  std::string disposition;     // Content-Disposition header
};

// Web UI for a Riden PSU: serves the page and a small JSON API.
//   GET  <path>/            the UI
//   GET  <path>/api/state   full state as JSON
//   GET  <path>/api/history recent measurements kept in RAM: after=<seq>, limit=<n> (paged);
//                           aggregate=1: the coarse history of the last day
//   POST <path>/api/set     voltage, current, ovp, ocp, output, buzzer, logo, boot_power,
//                           take_ok, take_out, backlight, language, recall, sync_clock,
//                           led_swap (1 = the status LED has red and green the other way round),
//                           http (0 = HTTPS only, asked for over HTTPS; the hotspot keeps HTTP),
//                           rest_api, mcp (0 = off), mcp_read_only (1 = only the reading tools),
//                           mcp_max_voltage, mcp_max_current (empty = no limit),
//                           auto_check (1 = look for new releases by itself),
//                           remote (0 = pause polling so the PSU keypad unlocks, 1 = resume)
//   POST <path>/api/preset  n, v, i, ovp, ocp
//   POST <path>/api/link    address, baud | reset=1
//   GET  <path>/api/info    the same as api/v1/info, also while the REST API is off
//   POST <path>/api/wifi    ssid, password | ip, netmask, gateway, dns1, dns2 | dhcp=1 | ap_password (own password) | ap_password_reset=1
//   POST <path>/api/ha-pairing  lets Home Assistant pair for the next 10 minutes
//   POST <path>/api/firmware check=1 (look for a release now) | install=1 (one-click update)
//   POST <path>/api/firmware/upload  a signed update image as the body (firmware_upload)
//   GET  <path>/api/logs    recent log lines (RAM): after=<seq> (paged)
//   POST <path>/api/reboot  reboot the dongle
//   POST <path>/api/factory-reset  erase WiFi, Home Assistant key and all settings, then reboot
// That API belongs to the page and may change with it. Integrations use the stable one:
//   <path>/api/v1/...       REST API v1, JSON (riden_api_v1.h, docs/api.md)
//   GET  <path>/llms.txt    how AI agents use the dongle (riden_llms.h, https://llmstxt.org)
//   POST <path>/mcp         MCP server for AI assistants (riden_mcp.h), if enabled
// The UI is also always reachable at /psu/ -- including while the WiFi setup
// (captive) portal owns the rest of the server.
// Setup mode (hotspot with the public password, see riden::SETUP_HOTSPOT_PASSWORD, or no password
// chosen yet on a new dongle): only the
// page, api/state (without PSU data), api/wifi and api/reboot answer; everything else gets 403.
static const char *const ALIAS_PATH = "/psu";

class RidenWeb : public Component,
                 public Parented<riden::Riden>
#ifdef USE_OTA_STATE_LISTENER
    ,
                 public ota::OTAGlobalStateListener
#endif
{
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  // Before WiFi and the captive portal, so our handler is registered first and
  // can claim /psu/ even while the portal answers every other request.
  float get_setup_priority() const override { return setup_priority::WIFI + 2.0f; }

  void set_base_path(const char *path) { this->base_path_ = path; }
  void set_credentials(const char *username, const char *password) {
    this->username_ = username;
    this->password_ = password;
  }
  // The own password (stored on the dongle) is the login too; a new dongle stays locked until it has one.
  void set_require_password(bool require) { this->require_password_ = require; }
  void set_index(const uint8_t *data, size_t size) {
    this->index_data_ = data;
    this->index_size_ = size;
  }
  void set_port(uint16_t port) { this->port_ = port; }
#ifdef USE_RIDEN_WEB_HTTPS
  // PEM of the authority that may endorse this dongle's own one (tools/dongle_ca.py).
  void set_vendor_authority(const char *pem) { this->vendor_authority_ = pem; }
#endif
  // MCP endpoint at <path>/mcp: read-only, and caps on the voltage/current it may set (0 = none).
  // Defaults: the page can change them, and turn MCP off.
  void set_mcp(bool read_only, float max_voltage, float max_current) {
    this->mcp_available_ = this->mcp_.enabled = true;
    this->mcp_.read_only = read_only;
    this->mcp_.max_voltage = max_voltage;
    this->mcp_.max_current = max_current;
  }
  // The board this firmware is built for, e.g. "ESP32-S3 Super Mini".
  void set_board(const char *board) { this->board_ = board; }
#ifdef USE_TEXT_SENSOR
  void set_board_text_sensor(text_sensor::TextSensor *sensor) { this->board_text_sensor_ = sensor; }
  void set_chip_text_sensor(text_sensor::TextSensor *sensor) { this->chip_text_sensor_ = sensor; }
  void set_flash_text_sensor(text_sensor::TextSensor *sensor) { this->flash_text_sensor_ = sensor; }
#endif
#ifdef USE_RIDEN_WEB_TEMPERATURE
  // Temperature sensor on the dongle's board. `component` is the same object: its flags tell whether it answers.
  void set_temperature(sensor::Sensor *sensor, Component *component) {
    this->temperature_ = sensor;
    this->temperature_component_ = component;
  }
#endif
  // RAM history: one averaged sample every `interval_ms`, `samples` kept (0 = off).
  void set_history(uint32_t interval_ms, size_t samples) {
    this->history_interval_ms_ = interval_ms;
    this->history_samples_ = samples;
  }
  // The same readings again, coarser and for longer: average, lowest and highest per interval.
  void set_aggregates(uint32_t interval_ms, size_t samples) {
    this->aggregate_interval_ms_ = interval_ms;
    this->aggregate_samples_ = samples;
  }

#ifdef USE_UPDATE
  // Firmware update entity (release manifest) behind the web UI's update button. As a component, its error flag
  // tells a failed release check. With `platform: http_request` its checks are made from here (see update_server.h).
  template<typename T> void set_update(T *update) {
    this->update_ = update;
    this->update_component_ = update;
    if constexpr (requires { update->set_source_url(""); update->set_update_interval(0); }) {
      this->update_source_ = [](Component *c) { return static_cast<T *>(c)->get_source_url(); };
      this->set_update_source_ = [](Component *c, const char *url) { static_cast<T *>(c)->set_source_url(url); };
      this->take_update_interval_ = [](Component *c) {
        const uint32_t interval = static_cast<T *>(c)->get_update_interval();
        static_cast<T *>(c)->set_update_interval(SCHEDULER_DONT_RUN);
        return interval;
      };
    }
  }
  // The project's update server ("https://..."), and the board's name in its releases ("xiao-c6").
  void set_update_server(const char *url, const char *board) {
    this->update_server_ = url;
    this->update_board_ = board;
  }
  // Whether the last look for a new release failed; empty before the first check. From the main loop only.
  optional<bool> update_check_failed() const;
#endif
#ifdef USE_OTA_STATE_LISTENER
  // Shows the progress of any firmware update (the main loop is busy while it flashes).
  void on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *comp) override;
#endif

  const std::string &get_base_path() const { return this->base_path_; }
  // An own hotspot password is stored (it unlocks PSU access over the hotspot).
  // For the status LED (from the main loop only).
  StatusLed get_status_led() const;
  // The board has a colour LED, so the page offers to swap its red and green.
  void set_rgb_led(bool rgb_led) { this->rgb_led_ = rgb_led; }
  // This LED takes its colours in RGB order instead of GRB: send red as green and the other way round.
  bool is_led_swapped() const { return this->led_swapped_; }
  bool hotspot_own_password() const { return this->hotspot_password_[0] != '\0'; }

  // True if `url` (path only) belongs to this UI; `sub` receives the part after the
  // matched prefix (the configured path or the /psu alias), `prefix` the prefix itself.
  bool match(const char *url, size_t len, std::string &sub, std::string &prefix) const;
  // Handles a request. Safe to call from the HTTP server task.
  void handle(const HttpRequest &request, HttpResponse &response);
#ifdef USE_RIDEN_WEB_UPLOAD
  // True for a request that sends a firmware file; its body goes to upload_data() part by part, then
  // handle() installs it. upload_abandon(): another request came in, so the upload's connection is gone.
  static bool is_upload(const std::string &sub) { return sub == "/api/firmware/upload"; }
  // `connection`: the server it came from. The other one's requests neither end nor disturb an upload.
  void upload_data(const void *connection, uint8_t *data, size_t len, size_t index, size_t total);
  void upload_abandon(const void *connection);
#endif
#ifdef USE_ESP32
  // handle() on the worker task (bigger stack); returns when it is done.
  void handle_on_worker(const HttpRequest &request, HttpResponse &response);
  static void worker_task_(void *arg);
#endif

 protected:
  void queue_(std::vector<Command> &commands);
  // Kept out of line: see handle().
  __attribute__((noinline)) void handle_page_(const HttpRequest &request, HttpResponse &response);
  __attribute__((noinline)) void handle_api_v1_(const HttpRequest &request, HttpResponse &response);
  __attribute__((noinline)) void handle_certificate_(const HttpRequest &request, HttpResponse &response);
  __attribute__((noinline)) void handle_mcp_(const HttpRequest &request, HttpResponse &response);
  // False for a browser request (it has an Origin) that did not address the dongle by its own
  // name or IP address: blocks DNS rebinding against the API and MCP endpoints.
  bool origin_allowed_(const HttpRequest &request) const;
  // A log line from ESPHome's logger (any task): kept for the Debug section.
  void on_log_(uint8_t level, const char *message, size_t len);
  // Whether the own password is the login as well, and whether a new dongle still waits for one.
  void load_access_();
  void save_access_(bool login, bool open_pairing);
  bool dongle_in_use_() const;
  // Closes the Home Assistant API to clients without a key, unless pairing is allowed or done.
  void update_pairing_();
  bool pairing_blocked_() const;  // our own key is in the API, so nobody can connect
  uint32_t pairing_left_s_() const;
  // The own hotspot password, stored on the dongle; applied to the AP before WiFi starts.
  void load_hotspot_();
  void save_hotspot_(const std::string &password);
  void dongle_info_(DongleInfo &info);
  void execute_(const Command &command);
#ifdef USE_RIDEN_WEB_UPLOAD
  __attribute__((noinline)) void handle_upload_(const HttpRequest &request, HttpResponse &response);
  void init_upload_();
#endif
#ifdef USE_UPDATE
  void publish_installed_version_();
  void init_update_();
  // Tells the update entity where to look: the update server, or (direct) GitHub.
  void set_check_source_(CheckReason reason, bool direct, bool once);
  void check_for_update_(const UpdateCheck &check);
  void on_update_state_();
  void save_install_(uint8_t state);
#endif
  void refresh_firmware_();
  void init_hardware_();
  void init_temperature_();
  void load_http_();
  void load_services_();
  void save_services_();
#if defined(USE_ESP32) && defined(USE_WIFI)
  void load_ip_();
  void update_ip_(uint32_t now);
  // WiFi has connected (event task): takes the fixed address, if one is set for this network.
  static void on_wifi_joined_(void *arg, const char *base, int32_t id, void *data);
#endif
#ifdef USE_WIFI
  void reconnect_wifi_();
  bool wifi_from_yaml_{false};  // the YAML names a network
#endif
#ifdef USE_ESP32
  void update_http_(uint32_t now);  // starts and stops the HTTP server
#endif
  void init_history_();
  void load_led_();
  void record_history_();
  HistoryView history_view_() const;  // hold history_mutex_ while using it
#ifdef USE_HOST
  void host_server_poll_();
  bool host_login_ok_(const HttpRequest &request) const;
  int listen_fd_{-1};
#endif

  std::string base_path_;  // "" for the root, else e.g. "/psu"
  const char *username_{nullptr};
  const char *password_{nullptr};
  const uint8_t *index_data_{nullptr};
  size_t index_size_{0};
  uint16_t port_{80};
  const char *board_{""};
  HardwareInfo hardware_;  // written once in setup(), before any request
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *board_text_sensor_{nullptr};
  text_sensor::TextSensor *chip_text_sensor_{nullptr};
  text_sensor::TextSensor *flash_text_sensor_{nullptr};
#endif
#ifdef USE_RIDEN_WEB_TEMPERATURE
  sensor::Sensor *temperature_{nullptr};  // nullptr after setup(): not on this board
  Component *temperature_component_{nullptr};
#endif
  bool rgb_led_{false};
  bool led_swapped_{false};
  ESPPreferenceObject led_pref_;
  uint32_t boot_id_{0};  // random, picked in setup()
  McpConfig mcp_;
  bool mcp_available_{false};
  bool rest_api_{true};
  ESPPreferenceObject services_pref_;
#if defined(USE_ESP32) && defined(USE_WIFI)
  Mutex ip_mutex_;
  StaticIp static_ip_;
  ESPPreferenceObject ip_pref_;
  bool ip_events_{false};  // on_wifi_joined_ is registered
  bool ip_save_{false};    // a trial succeeded: the main loop stores it
#endif
  std::string log_secret_;  // the hotspot's password, which ESPHome logs; "" while it is the public one
  char hotspot_password_[64]{};  // "" = the public setup password
  Mutex log_mutex_;
  LogBuffer logs_;
  ESPPreferenceObject hotspot_pref_;
  bool require_password_{false};
  bool login_on_{false};  // the own password is the login (set before the first request, see setup())
  ESPPreferenceObject access_pref_;
  bool pairing_open_{false};
  uint32_t pairing_opened_ms_{0};
  uint32_t pairing_window_s_{600};
  uint8_t block_key_[32]{};  // random, never leaves the RAM
#ifdef USE_ESP32
  void *worker_{nullptr};               // TaskHandle_t of the request worker
  void *volatile worker_job_{nullptr};  // the WorkerJob being handled
  Mutex worker_mutex_;                  // the HTTP and the HTTPS server share the worker
  bool http_listening_{false};
  uint32_t http_not_needed_ms_{0};  // when HTTPS (or no network) last made HTTP dispensable
#endif
  bool http_on_{true};  // false: HTTPS only
  ESPPreferenceObject http_pref_;
#ifdef USE_RIDEN_WEB_HTTPS
  HttpsServer https_;
  const char *vendor_authority_{nullptr};
#endif

  // Firmware/pairing info for the HTTP task, refreshed on the main loop.
  Mutex firmware_mutex_;
  FirmwareInfo firmware_;
  uint32_t last_firmware_refresh_{0};
#ifdef USE_RIDEN_WEB_UPLOAD
  FirmwareUpload upload_;
  Mutex upload_mutex_;
  const void *upload_connection_{nullptr};  // whose upload it is
#endif
  bool ota_active_{false};      // a firmware upload is running (guarded by firmware_mutex_)
  bool install_failed_{false};  // the last upload failed: the update's error flag is about that
#ifdef USE_UPDATE
  update::UpdateEntity *update_{nullptr};
  Component *update_component_{nullptr};
  const char *(*update_source_)(Component *){nullptr};
  void (*set_update_source_)(Component *, const char *){nullptr};
  uint32_t (*take_update_interval_)(Component *){nullptr};
  std::string github_manifest_;  // the update entity's own source
  std::string update_server_;    // "": none, only GitHub
  const char *update_board_{""};
  UpdateSchedule schedule_;
  ESPPreferenceObject auto_check_pref_;
  StoredInstall install_;
  const char *install_result_{""};  // for the next report, "" once the server has it
  bool reset_reported_{false};
  bool install_started_{false};
  bool ask_github_{false};  // installing from the update server failed
  ESPPreferenceObject install_pref_;
#endif

  Mutex pending_mutex_;
  std::vector<Command> pending_;

  // History in RAM only. Written by loop(), read by the HTTP task.
  uint32_t history_interval_ms_{5000};
  size_t history_samples_{1440};
  Mutex history_mutex_;
  HistoryBuffer history_;
  HistoryBucket bucket_;
  uint32_t aggregate_interval_ms_{0};
  size_t aggregate_samples_{0};
  AggregateBuffer aggregates_;
  HistoryBucket aggregate_bucket_;
  uint32_t last_aggregate_ms_{0};
  uint32_t last_reading_ms_{0};
  uint32_t last_sample_ms_{0};
};

}  // namespace riden_web
}  // namespace esphome
