#pragma once

#include <fstream>
#include <string>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/log.h"
#include "esphome/components/update/update_entity.h"

namespace esphome {
namespace fake_update {

// Test stand-in for http_request's update entity (which can't flash on the host):
// check() reads the "latest release" version from a file (empty or missing: none; "ERROR": nothing can be reached;
// "SERVER DOWN": only GitHub can). The addresses asked are listed in "<file>.checks".
// perform() takes 3 s, then records the install in "<file>.installed".
class FakeUpdate : public update::UpdateEntity, public PollingComponent {
 public:
  void set_latest_file(const char *file) { this->file_ = file; }
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_source_url(const char *url) { this->source_ = url; }
  const char *get_source_url() const { return this->source_.c_str(); }
  void update() override { this->check(); }

  void check() override {
    const std::string source = this->source_;
    const bool server = source.find("/v1/manifest?") != std::string::npos;
    std::ofstream(this->file_ + ".checks", std::ios::app) << source << "\n";
    std::string latest;
    std::ifstream in(this->file_);
    if (in)
      std::getline(in, latest);
    if (latest == "ERROR" || (latest == "SERVER DOWN" && server)) {
      this->status_set_error(LOG_STR("Failed to fetch manifest"));  // as http_request's update does
      return;
    }
    if (latest == "SERVER DOWN")
      latest = ESPHOME_PROJECT_VERSION;
    this->status_clear_error();
    this->update_info_.firmware_url = source.substr(0, source.find('/', 8)) + (server ? "/v1/firmware.bin" : "/firmware.bin");
    // As with http_request's update, nothing is known before the first good check.
    this->update_info_.current_version = ESPHOME_PROJECT_VERSION;
    this->update_info_.title = "Test firmware";
    this->update_info_.latest_version = latest;
    this->update_info_.release_url = latest.empty() ? "" : "https://example.invalid/releases/" + latest;
    this->state_ = latest.empty() || latest == this->update_info_.current_version ? update::UPDATE_STATE_NO_UPDATE
                                                                                 : update::UPDATE_STATE_AVAILABLE;
    this->publish_state();
  }

  void perform(bool force) override {
    if (this->state_ != update::UPDATE_STATE_AVAILABLE && !force)
      return;
    this->state_ = update::UPDATE_STATE_INSTALLING;
    this->update_info_.has_progress = true;
    this->update_info_.progress = 50;
    this->publish_state();
    this->set_timeout(3000, [this]() {
      std::ofstream(this->file_ + ".installed") << this->update_info_.latest_version << "\n";
      this->update_info_.has_progress = false;
      this->state_ = update::UPDATE_STATE_NO_UPDATE;
      this->publish_state();
    });
  }

 protected:
  std::string file_;
  std::string source_;
};

}  // namespace fake_update
}  // namespace esphome
