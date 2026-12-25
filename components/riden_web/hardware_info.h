// The dongle's own hardware (chip, flash, PSRAM), as esptool shows it over USB. The data and its
// texts are framework-independent and host unit-testable; read_hardware_info() needs the chip.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace esphome {
namespace riden_web {

struct HardwareInfo {
  std::string chip{};      // type and package, e.g. "ESP32-S3 (QFN56)"; "" if not known (host build)
  std::string revision{};  // "v0.2"
  std::vector<const char *> features{};
  int cores{0};
  int cpu_mhz{0};
  int crystal_mhz{0};
  uint32_t flash_size{0};  // bytes, as the flash chip reports it; 0: not known
  uint32_t flash_id{0};    // JEDEC id: manufacturer (8 bits), device (16 bits)
  bool flash_embedded{false};  // in the chip's package
  const char *flash_mode{""};  // "DIO", "QIO", ...
  int flash_mhz{0};
  uint32_t psram_size{0};  // PSRAM in the chip's package, bytes
  const char *psram_vendor{""};
};

// Reads the chip's registers, eFuses and flash id: once, at the start.
void read_hardware_info(HardwareInfo &info);

// Name for a JEDEC manufacturer id, "" if not one of those found on ESP32 boards.
inline const char *flash_manufacturer(uint32_t flash_id) {
  switch ((flash_id >> 16) & 0xFF) {
    case 0x20:
    case 0x46:
      return "XMC";
    case 0x5E:
      return "Zbit";
    case 0x68:
      return "Boya";
    case 0x85:
      return "Puya";
    case 0x9D:
      return "ISSI";
    case 0xA1:
      return "Fudan";
    case 0xC2:
      return "Macronix";
    case 0xC8:
      return "GigaDevice";
    case 0xCD:
      return "TH";
    case 0xEF:
      return "Winbond";
    default:
      return "";
  }
}

// One line each for Home Assistant: "ESP32-S3 (QFN56) v0.2" and "4 MB XMC (embedded)".
inline std::string chip_summary(const HardwareInfo &h) { return h.chip.empty() ? "" : h.chip + " " + h.revision; }

inline std::string flash_summary(const HardwareInfo &h) {
  if (h.flash_size == 0)
    return "";
  std::string text = std::to_string(h.flash_size >> 20) + " MB";
  const char *manufacturer = flash_manufacturer(h.flash_id);
  if (manufacturer[0] != 0)
    text += std::string(" ") + manufacturer;
  return text + (h.flash_embedded ? " (embedded)" : " (external)");
}

// "chip", "flash" and "psram" as JSON members; null when not known (psram: none in the package).
template<typename Writer> void write_hardware(Writer &j, const HardwareInfo &h) {
  j.key("chip");
  if (h.chip.empty()) {
    j.null();
  } else {
    j.begin_object();
    j.key("name");
    j.string(h.chip.c_str());
    j.key("revision");
    j.string(h.revision.c_str());
    j.key("cores");
    j.integer(h.cores);
    j.key("cpu_mhz");
    j.integer(h.cpu_mhz);
    j.key("crystal_mhz");
    j.integer(h.crystal_mhz);
    j.key("features");
    j.begin_array();
    for (const char *f : h.features)
      j.string(f);
    j.end_array();
    j.end_object();
  }
  j.key("flash");
  if (h.flash_size == 0) {
    j.null();
  } else {
    char id[8];
    j.begin_object();
    j.key("size");
    j.integer(h.flash_size);
    j.key("manufacturer");
    j.string(flash_manufacturer(h.flash_id));
    j.key("manufacturer_id");
    snprintf(id, sizeof(id), "%02x", unsigned((h.flash_id >> 16) & 0xFF));
    j.string(id);
    j.key("device_id");
    snprintf(id, sizeof(id), "%04x", unsigned(h.flash_id & 0xFFFF));
    j.string(id);
    j.key("embedded");
    j.boolean(h.flash_embedded);
    j.key("mode");
    j.string(h.flash_mode);
    j.key("mhz");
    j.integer(h.flash_mhz);
    j.end_object();
  }
  j.key("psram");
  if (h.psram_size == 0) {
    j.null();
  } else {
    j.begin_object();
    j.key("size");
    j.integer(h.psram_size);
    j.key("vendor");
    j.string(h.psram_vendor);
    j.end_object();
  }
}

}  // namespace riden_web
}  // namespace esphome
