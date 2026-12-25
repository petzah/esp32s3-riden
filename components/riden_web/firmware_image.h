#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "riden_web_api.h"

namespace esphome {
namespace riden_web {

// The start of an ESP32 app image: image header (24 bytes), first segment header (8), then the
// app description with the project version. Enough to tell what a file is before writing any of it.
static const size_t IMAGE_HEAD_SIZE = 80;

inline const char *image_chip_name(uint16_t chip_id) {
  switch (chip_id) {
    case 5:
      return "ESP32-C3";
    case 9:
      return "ESP32-S3";
    case 13:
      return "ESP32-C6";
    case 23:
      return "ESP32-C5";
    default:
      return "another chip";
  }
}

// Checks the first IMAGE_HEAD_SIZE bytes of an uploaded file. Returns "" if it can be an update for
// this dongle, else what is wrong with it. `refuse_older`: also refuse versions below `current`.
// This only saves the time of a useless upload: the signature and the version are checked again on
// the complete image.
inline std::string check_image_head(const uint8_t *head, uint16_t chip_id, const char *current, bool refuse_older) {
  static const uint8_t APP_MAGIC[4] = {0x32, 0x54, 0xCD, 0xAB};
  if (head[0] != 0xE9 || memcmp(head + 32, APP_MAGIC, sizeof(APP_MAGIC)) != 0) {
    // A factory image starts with the bootloader, or with empty flash before it (ESP32-C5).
    bool empty = true;
    for (size_t i = 0; i < IMAGE_HEAD_SIZE; i++)
      empty = empty && head[i] == 0xFF;
    if (head[0] == 0xE9 || empty)
      return "this looks like a factory image, which is for flashing over USB; use the .ota.bin file";
    return "this is not a firmware image; use the .ota.bin file";
  }
  const uint16_t image_chip = head[12] | (head[13] << 8);
  if (image_chip != chip_id)
    return std::string("this firmware is for ") + image_chip_name(image_chip) + ", but this dongle has an " +
           image_chip_name(chip_id);
  char version[33] = {};
  memcpy(version, head + 48, 32);
  for (char &c : version) {
    if (c != '\0' && (c < 0x20 || c > 0x7E))
      c = '?';
  }
  if (refuse_older && detail::version_newer(current, version))
    return std::string("version ") + version + " is older than the installed " + current +
           "; going back takes a USB flash";
  return "";
}

}  // namespace riden_web
}  // namespace esphome
