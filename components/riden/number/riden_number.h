#pragma once

#include <cmath>

#include "esphome/components/number/number.h"
#include "../riden.h"

namespace esphome {
namespace riden {

// A writable, scaled holding register (voltage/current set point, OVP, ...).
class RidenNumber : public number::Number, public RidenListener, public Parented<Riden> {
 public:
  void set_register(uint16_t reg) { this->register_ = reg; }
  void set_scale(Scale scale) { this->scale_ = scale; }

  void on_riden_update() override {
    if (!this->parent_->is_model_detected() || !this->parent_->has_register(this->register_))
      return;
    float value = this->parent_->decode(this->scale_, this->parent_->get_register(this->register_));
    if (!this->has_state() || std::fabs(value - this->state) > 1e-6f)
      this->publish_state(value);
  }

 protected:
  void control(float value) override { this->parent_->write_scaled(this->register_, this->scale_, value); }

  uint16_t register_{0};
  Scale scale_{Scale::RAW};
};

}  // namespace riden
}  // namespace esphome
