#pragma once

#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "esphome/components/riden/riden.h"
#ifdef USE_UPDATE
#include "esphome/components/update/update_entity.h"
#endif
#ifdef USE_OTA_STATE_LISTENER
#include "esphome/components/ota/ota_backend.h"
#endif

#include "history.h"
#include "riden_web_api.h"

namespace esphome {
namespace riden_web {

struct HttpResponse {
  int status{200};
  const char *content_type{"application/json"};
  std::string body;
  const uint8_t *static_data{nullptr};  // pre-gzipped page
  size_t static_size{0};
  std::string location;  // set for redirects
};

// Web UI for a Riden PSU: serves the page and a small JSON API.
//   GET  <path>/            the UI
//   GET  <path>/api/state   full state as JSON
//   GET  <path>/api/history recent measurements kept in RAM: after=<seq>, limit=<n> (paged)
//   POST <path>/api/set     voltage, current, ovp, ocp, output, buzzer, logo, boot_power,
//                           take_ok, take_out, backlight, language, recall, sync_clock,
//                           remote (0 = pause polling so the PSU keypad unlocks, 1 = resume)
//   POST <path>/api/preset  n, v, i, ovp, ocp
//   POST <path>/api/link    address, baud | reset=1
//   POST <path>/api/wifi    ssid, password
//   POST <path>/api/firmware check=1 (look for a release now) | install=1 (one-click update)
// The UI is also always reachable at /psu/ -- including while the WiFi setup
// (captive) portal owns the rest of the server.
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
  void set_index(const uint8_t *data, size_t size) {
    this->index_data_ = data;
    this->index_size_ = size;
  }
  void set_port(uint16_t port) { this->port_ = port; }
  // RAM history: one averaged sample every `interval_ms`, `samples` kept (0 = off).
  void set_history(uint32_t interval_ms, size_t samples) {
    this->history_interval_ms_ = interval_ms;
    this->history_samples_ = samples;
  }

#ifdef USE_UPDATE
  // Firmware update entity (release manifest) behind the web UI's update button.
  // `component` is the same object: its error flag tells a failed release check.
  void set_update(update::UpdateEntity *update, Component *component) {
    this->update_ = update;
    this->update_component_ = component;
  }
#endif
#ifdef USE_OTA_STATE_LISTENER
  // Shows the progress of any firmware update (the main loop is busy while it flashes).
  void on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *comp) override;
#endif

  const std::string &get_base_path() const { return this->base_path_; }
  const char *get_username() const { return this->username_; }
  const char *get_password() const { return this->password_; }

  // True if `url` (path only) belongs to this UI; `sub` receives the part after the
  // matched prefix (the configured path or the /psu alias), `prefix` the prefix itself.
  bool match(const char *url, size_t len, std::string &sub, std::string &prefix) const;
  // Handles a request. Safe to call from the HTTP server task.
  void handle(bool is_post, const std::string &prefix, const std::string &sub, const ParamGetter &params,
              HttpResponse &response);

 protected:
  void queue_(std::vector<Command> &commands);
  void dongle_info_(DongleInfo &info);
  void execute_(const Command &command);
  void refresh_firmware_();
  void init_history_();
  void record_history_();
#ifdef USE_HOST
  void host_server_poll_();
  int listen_fd_{-1};
#endif

  std::string base_path_;  // "" for the root, else e.g. "/psu"
  const char *username_{nullptr};
  const char *password_{nullptr};
  const uint8_t *index_data_{nullptr};
  size_t index_size_{0};
  uint16_t port_{80};
  uint32_t boot_id_{0};  // random, picked in setup()

  // Firmware/pairing info for the HTTP task, refreshed on the main loop.
  Mutex firmware_mutex_;
  FirmwareInfo firmware_;
  uint32_t last_firmware_refresh_{0};
  bool ota_active_{false};      // a firmware upload is running (guarded by firmware_mutex_)
  bool install_failed_{false};  // the last upload failed: the update's error flag is about that
#ifdef USE_UPDATE
  update::UpdateEntity *update_{nullptr};
  Component *update_component_{nullptr};
#endif

  Mutex pending_mutex_;
  std::vector<Command> pending_;

  // History in RAM only. Written by loop(), read by the HTTP task.
  uint32_t history_interval_ms_{5000};
  size_t history_samples_{1440};
  Mutex history_mutex_;
  HistoryBuffer history_;
  HistoryBucket bucket_;
  uint32_t last_reading_ms_{0};
  uint32_t last_sample_ms_{0};
};

}  // namespace riden_web
}  // namespace esphome
