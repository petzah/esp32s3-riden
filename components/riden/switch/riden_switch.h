#pragma once

#include "esphome/components/switch/switch.h"
#include "../riden.h"

namespace esphome {
namespace riden {

// A boolean holding register (output enable, buzzer, ...).
class RidenSwitch : public switch_::Switch, public RidenListener, public Parented<Riden> {
 public:
  void set_register(uint16_t reg) { this->register_ = reg; }

  void on_riden_update() override {
    if (!this->parent_->has_register(this->register_))
      return;
    bool value = this->parent_->get_register(this->register_) != 0;
    if (!this->published_ || value != this->state) {
      this->published_ = true;
      this->publish_state(value);
    }
  }

 protected:
  // State is published once the PSU has acknowledged the write.
  void write_state(bool state) override { this->parent_->write_register(this->register_, state ? 1 : 0); }

  uint16_t register_{0};
  bool published_{false};
};

}  // namespace riden
}  // namespace esphome
