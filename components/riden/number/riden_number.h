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
  // OVP/OCP limit: follows the recalled preset instead of a fixed register.
  void set_protection(bool current) {
    this->protection_ = true;
    this->current_ = current;
  }

  void on_riden_update() override {
    const uint16_t reg = this->register_now_();
    if (!this->parent_->is_model_detected() || !this->parent_->has_register(reg))
      return;
    float value = this->parent_->decode(this->scale_, this->parent_->get_register(reg));
    if (!this->has_state() || std::fabs(value - this->state) > 1e-6f)
      this->publish_state(value);
  }

 protected:
  void control(float value) override {
    if (this->protection_) {
      this->parent_->write_protection(this->current_, value);
    } else {
      this->parent_->write_scaled(this->register_, this->scale_, value);
    }
  }
  uint16_t register_now_() const {
    return this->protection_ ? this->parent_->active_protection_register(this->current_) : this->register_;
  }

  uint16_t register_{0};
  Scale scale_{Scale::RAW};
  bool protection_{false};
  bool current_{false};
};

}  // namespace riden
}  // namespace esphome
