#pragma once

#include "esphome/components/select/select.h"
#include "esphome/core/controller_registry.h"
#include "esphome/core/defines.h"
#include "../riden.h"

namespace esphome {
namespace riden {

// Memory preset: M0 (the manual setting, active after the PSU is turned on) or M1..M9. Selecting
// one recalls it on the PSU.
class RidenPresetSelect : public select::Select, public RidenListener, public Parented<Riden> {
 public:
  void on_riden_update() override {
    if (this->parent_->is_preset_unknown() && this->has_state()) {
      this->set_has_state(false);  // Home Assistant shows "unknown"
#if defined(USE_SELECT) && defined(USE_CONTROLLER_REGISTRY)
      ControllerRegistry::notify_select_update(this);
#endif
    }
    if (!this->parent_->has_register(reg::PRESET))
      return;
    uint16_t preset = this->parent_->get_register(reg::PRESET);
    if (preset >= this->size())
      return;
    if (!this->has_state() || this->active_index_ != preset)
      this->publish_state(size_t(preset));
  }

 protected:
  void control(size_t index) override { this->parent_->recall_preset(uint8_t(index)); }
};

// How often measurements are reported to Home Assistant. Works without the PSU.
class RidenHaReportSelect : public select::Select, public RidenListener, public Parented<Riden> {
 public:
  void on_riden_update() override {
    int index = ha_report_index(this->parent_->get_ha_report_interval());
    if (index >= 0 && (!this->has_state() || this->active_index_ != size_t(index)))
      this->publish_state(size_t(index));
  }

 protected:
  void control(size_t index) override {
    if (index < HA_REPORT_OPTIONS)
      this->parent_->set_ha_report_interval(HA_REPORT_SECONDS[index]);
  }
};

// How often the PSU is checked while the keypad is released. Works without the PSU.
class RidenReleasedCheckSelect : public select::Select, public RidenListener, public Parented<Riden> {
 public:
  void on_riden_update() override {
    int index = released_check_index(this->parent_->get_released_check());
    if (index >= 0 && (!this->has_state() || this->active_index_ != size_t(index)))
      this->publish_state(size_t(index));
  }

 protected:
  void control(size_t index) override {
    if (index < RELEASED_CHECK_OPTIONS)
      this->parent_->set_released_check(RELEASED_CHECK_SECONDS[index]);
  }
};

}  // namespace riden
}  // namespace esphome
