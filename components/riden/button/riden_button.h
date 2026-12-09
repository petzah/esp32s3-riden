#pragma once

#include "esphome/components/button/button.h"
#include "../riden.h"

namespace esphome {
namespace riden {

class RidenSyncClockButton : public button::Button, public Parented<Riden> {
 protected:
  void press_action() override { this->parent_->sync_clock(); }
};

}  // namespace riden
}  // namespace esphome
