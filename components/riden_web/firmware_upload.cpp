#include "firmware_upload.h"
#ifdef USE_RIDEN_WEB_UPLOAD

#include <algorithm>
#include <cstdio>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/version.h"

namespace esphome {
namespace riden_web {

static const char *const TAG = "riden_web.upload";

// The HTTP server gives up on a silent connection after 5 s, without telling its handlers.
static const uint32_t STALE_MS = 15000;

#ifdef ESPHOME_PROJECT_VERSION
static const char *const CURRENT_VERSION = ESPHOME_PROJECT_VERSION;
#else
static const char *const CURRENT_VERSION = ESPHOME_VERSION;
#endif

void FirmwareUpload::start(size_t total) {
  LockGuard guard(this->mutex_);
  this->abandon_();
  this->active_ = true;
  this->total_ = total;
  this->received_ = 0;
  this->status_ = 200;
  this->error_.clear();
  this->last_data_ms_ = millis();
  if (total < IMAGE_HEAD_SIZE)
    this->fail_(422, "this is not a firmware image; use the .ota.bin file");
}

void FirmwareUpload::write(uint8_t *data, size_t len) {
  LockGuard guard(this->mutex_);
  if (!this->active_)
    return;
  this->write_(data, len);
  this->last_data_ms_ = millis();  // after writing: erasing flash can take a while
}

void FirmwareUpload::write_(uint8_t *data, size_t len) {
  if (this->status_ != 200)
    return;  // refused: the rest of the file is read and dropped
  if (this->received_ < IMAGE_HEAD_SIZE) {
    const size_t part = std::min(len, IMAGE_HEAD_SIZE - this->received_);
    memcpy(this->head_ + this->received_, data, part);
    this->received_ += part;
    data += part;
    len -= part;
    if (this->received_ < IMAGE_HEAD_SIZE)
      return;
#ifdef USE_ESP32
#ifdef USE_OTA_DOWNGRADE_PROTECTION
    const bool refuse_older = true;
#else
    const bool refuse_older = false;
#endif
    std::string error = check_image_head(this->head_, CONFIG_IDF_FIRMWARE_CHIP_ID, CURRENT_VERSION, refuse_older);
    if (!error.empty()) {
      this->fail_(422, std::move(error));
      return;
    }
#endif
    auto backend = ota::make_ota_backend();
    const auto code = backend->begin(this->total_);
    if (code == ota::OTA_RESPONSE_ERROR_UPDATE_BUSY) {
      this->fail_(409, "another update is being installed");
      return;
    }
    ESP_LOGI(TAG, "Firmware upload: %u bytes", unsigned(this->total_));
    this->backend_ = std::move(backend);
    this->last_progress_ms_ = millis();
    this->on_state_(ota::OTA_STARTED, 0, 0);
    if (code != ota::OTA_RESPONSE_OK) {
      this->backend_failed_(code);
      return;
    }
    const auto written = this->backend_->write(this->head_, IMAGE_HEAD_SIZE);
    if (written != ota::OTA_RESPONSE_OK) {
      this->backend_failed_(written);
      return;
    }
  }
  if (len == 0)
    return;
  const auto code = this->backend_->write(data, len);
  if (code != ota::OTA_RESPONSE_OK) {
    this->backend_failed_(code);
    return;
  }
  this->received_ += len;
  const uint32_t now = millis();
  if (now - this->last_progress_ms_ >= 1000) {
    this->last_progress_ms_ = now;
    this->on_state_(ota::OTA_IN_PROGRESS, this->received_ * 100.0f / this->total_, 0);
  }
}

int FirmwareUpload::finish(std::string &error) {
  LockGuard guard(this->mutex_);
  if (!this->active_) {
    error = "send the .ota.bin file as the request body (Content-Type: application/octet-stream)";
    return 400;
  }
  if (this->status_ == 200) {
    const auto code = this->backend_ != nullptr && this->received_ == this->total_ ? this->backend_->end()
                                                                                   : ota::OTA_RESPONSE_ERROR_UPDATE_END;
    if (code == ota::OTA_RESPONSE_OK) {
      ESP_LOGI(TAG, "Firmware upload complete: restarting");
      this->backend_.reset();
      this->on_state_(ota::OTA_COMPLETED, 100, 0);
    } else {
      this->backend_failed_(code);
    }
  }
  this->active_ = false;
  error = std::move(this->error_);
  this->error_.clear();
  return this->status_;
}

void FirmwareUpload::abandon() {
  LockGuard guard(this->mutex_);
  this->abandon_();
}

void FirmwareUpload::abandon_if_stale(uint32_t now) {
  if (!this->mutex_.try_lock())
    return;  // busy writing or checking, so it is alive
  // Signed: data may have come in after `now` was taken.
  if (this->active_ && int32_t(now - this->last_data_ms_) > int32_t(STALE_MS))
    this->abandon_();
  this->mutex_.unlock();
}

void FirmwareUpload::abandon_() {
  if (!this->active_)
    return;
  this->active_ = false;
  this->error_.clear();
  if (this->backend_ == nullptr)
    return;
  ESP_LOGW(TAG, "Firmware upload broken off after %u of %u bytes: nothing changed", unsigned(this->received_),
           unsigned(this->total_));
  this->backend_->abort();
  this->backend_.reset();
  this->on_state_(ota::OTA_ABORT, 0, 0);
}

void FirmwareUpload::fail_(int status, std::string error) {
  ESP_LOGW(TAG, "Firmware upload refused: %s", error.c_str());
  this->status_ = status;
  this->error_ = std::move(error);
}

void FirmwareUpload::backend_failed_(ota::OTAResponseTypes code) {
  if (this->backend_ != nullptr) {
    this->backend_->abort();
    this->backend_.reset();
  }
  this->on_state_(ota::OTA_ERROR, 0, uint8_t(code));
  switch (code) {
    case ota::OTA_RESPONSE_ERROR_SIGNATURE_INVALID:
      this->fail_(422, "the file is damaged, or not signed with a key this dongle accepts");
      break;
    case ota::OTA_RESPONSE_ERROR_VERSION_DOWNGRADE:
      this->fail_(422, "the file's version is older than the installed one; going back takes a USB flash");
      break;
    case ota::OTA_RESPONSE_ERROR_ESP32_NOT_ENOUGH_SPACE:
      this->fail_(422, "the file is too big for this dongle's flash");
      break;
    case ota::OTA_RESPONSE_ERROR_MAGIC:
    case ota::OTA_RESPONSE_ERROR_UPDATE_END:
      this->fail_(422, "the file is damaged or not a firmware image");
      break;
    default: {
      char text[64];
      snprintf(text, sizeof(text), "writing the firmware failed (error 0x%02X)", unsigned(code));
      this->fail_(500, text);
    }
  }
}

}  // namespace riden_web
}  // namespace esphome
#endif
