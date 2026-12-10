#pragma once

#include "esphome/components/select/select.h"
#include "../riden.h"

namespace esphome {
namespace riden {

// Memory preset M1..M9: selecting one recalls it on the PSU.
class RidenPresetSelect : public select::Select, public RidenListener, public Parented<Riden> {
 public:
  void on_riden_update() override {
    if (!this->parent_->has_register(reg::PRESET))
      return;
    uint16_t preset = this->parent_->get_register(reg::PRESET);
    if (preset < 1 || preset > this->size())
      return;
    size_t index = preset - 1;
    if (!this->has_state() || this->active_index_ != index)
      this->publish_state(index);
  }

 protected:
  void control(size_t index) override { this->parent_->write_register(reg::PRESET, uint16_t(index + 1)); }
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
