#pragma once

#include "esphome/core/defines.h"
#ifdef USE_RIDEN_WEB_UPLOAD

#include <functional>
#include <string>

#include "esphome/components/ota/ota_backend_factory.h"
#include "esphome/core/helpers.h"
#include "firmware_image.h"

namespace esphome {
namespace riden_web {

// A firmware file sent by the browser, written to flash as it arrives. The HTTP server handles one
// request at a time, so there is one upload at most. All calls come from the HTTP server's task (and
// its worker), except abandon_if_stale(), which the main loop calls.
class FirmwareUpload {
 public:
  using StateCallback = std::function<void(ota::OTAState state, float progress, uint8_t error)>;
  // Called on the HTTP task when an update starts, advances, ends or fails.
  void set_state_callback(StateCallback callback) { this->on_state_ = std::move(callback); }

  // The first part of a file of `total` bytes is about to arrive. Ends an upload left unfinished.
  void start(size_t total);
  void write(uint8_t *data, size_t len);
  // The whole file has arrived: checks it and makes it the firmware to start next. Returns the HTTP
  // status, with `error` set unless it is 200. The signature check needs the worker's bigger stack.
  int finish(std::string &error);
  // The connection broke before the file was complete. Does nothing if no upload is running.
  void abandon();
  void abandon_if_stale(uint32_t now);
  bool is_active() {
    LockGuard guard(this->mutex_);
    return this->active_;
  }

 protected:
  void write_(uint8_t *data, size_t len);
  void abandon_();
  void fail_(int status, std::string error);
  void backend_failed_(ota::OTAResponseTypes code);

  Mutex mutex_;  // against abandon_if_stale()
  StateCallback on_state_;
  ota::OTABackendPtr backend_;  // set once the file's start has been accepted
  uint8_t head_[IMAGE_HEAD_SIZE];
  size_t total_{0};
  size_t received_{0};
  uint32_t last_data_ms_{0};
  uint32_t last_progress_ms_{0};
  bool active_{false};
  int status_{200};
  std::string error_;
};

}  // namespace riden_web
}  // namespace esphome
#endif
