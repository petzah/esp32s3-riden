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

}  // namespace riden
}  // namespace esphome
