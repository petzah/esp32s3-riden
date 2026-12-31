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
// check() reads the "latest release" version from a file (empty or missing: none;
// "ERROR": the release server can't be reached);
// perform() takes 3 s, then records the install in "<file>.installed".
class FakeUpdate : public update::UpdateEntity, public Component {
 public:
  void set_latest_file(const char *file) { this->file_ = file; }
  float get_setup_priority() const override { return setup_priority::DATA; }

  void check() override {
    std::string latest;
    std::ifstream in(this->file_);
    if (in)
      std::getline(in, latest);
    if (latest == "ERROR") {
      this->status_set_error(LOG_STR("Failed to fetch manifest"));  // as http_request's update does
      return;
    }
    this->status_clear_error();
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
};

}  // namespace fake_update
}  // namespace esphome
