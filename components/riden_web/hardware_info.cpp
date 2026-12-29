#include "hardware_info.h"

#include <cstdlib>

#include "esphome/core/defines.h"

#ifdef USE_ESP32
#include <esp_chip_info.h>
#include <esp_efuse.h>
#include <esp_efuse_table.h>
#include <esp_flash.h>
#include <esp_private/esp_clk.h>
#include <sdkconfig.h>
#endif

namespace esphome {
namespace riden_web {

#ifdef USE_ESP32

static uint32_t efuse(const esp_efuse_desc_t *field[], size_t bits) {
  uint32_t value = 0;
  return esp_efuse_read_field_blob(field, &value, bits) == ESP_OK ? value : 0;
}

// Chip type with its package, features and embedded PSRAM: the meaning of the eFuse values
// differs per chip (the tables are esptool's, esptool/targets/<chip>.py).
static void read_package(HardwareInfo &info) {
#ifdef CONFIG_IDF_TARGET_ESP32  // has neither eFuse; only the emulator in tests/qemu.sh uses it
  const uint32_t package = 0, flash_cap = 0;
#else
  const uint32_t package = efuse(ESP_EFUSE_PKG_VERSION, 3);
  const uint32_t flash_cap = efuse(ESP_EFUSE_FLASH_CAP, 3);
#endif
  info.flash_embedded = flash_cap != 0;
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  info.chip = package == 0 ? "ESP32-S3 (QFN56)" : package == 1 ? "ESP32-S3-PICO-1 (LGA56)" : "ESP32-S3";
  info.features = {"Wi-Fi", "BT 5 (LE)", "LP core"};
  static const uint8_t PSRAM_MB[8] = {0, 8, 2, 16, 4, 0, 0, 0};
  static const char *const PSRAM_VENDOR[4] = {"", "AP_3v3", "AP_1v8", ""};
  info.psram_size = uint32_t(PSRAM_MB[efuse(ESP_EFUSE_PSRAM_CAP, 3) & 7]) << 20;
  info.psram_vendor = PSRAM_VENDOR[efuse(ESP_EFUSE_PSRAM_VENDOR, 2) & 3];
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  static const char *const NAMES[4] = {"ESP32-C3 (QFN32)", "ESP8685 (QFN28)", "ESP32-C3 AZ (QFN32)", "ESP8686 (QFN24)"};
  info.chip = package < 4 ? NAMES[package] : "ESP32-C3";
  info.features = {"Wi-Fi", "BT 5 (LE)"};
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
  info.chip = package == 0                     ? "ESP32-C6 (QFN40)"
              : package == 1 && flash_cap == 1 ? "ESP32-C6FH4 (QFN32)"
              : package == 1 && flash_cap == 2 ? "ESP32-C6FH8 (QFN32)"
                                               : "ESP32-C6";
  info.features = {"Wi-Fi 6", "BT 5 (LE)", "IEEE 802.15.4", "LP core"};
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
  // Named after temperature range (N/H), embedded flash and PSRAM.
  const uint32_t temperature = efuse(ESP_EFUSE_TEMP, 2), psram_cap = efuse(ESP_EFUSE_PSRAM_CAP, 3);
  info.chip = "ESP32-C5";
  info.chip += temperature == 0 ? "N" : temperature == 1 ? "H" : "";
  info.chip += flash_cap == 1 ? "F4" : "";
  info.chip += psram_cap == 1 ? "R4" : psram_cap == 2 ? "R8" : "";
  info.features = {"Wi-Fi 6 (dual-band)", "BT 5 (LE)", "IEEE 802.15.4", "LP core"};
  info.psram_size = psram_cap == 1 ? 4UL << 20 : psram_cap == 2 ? 8UL << 20 : 0;
  info.psram_vendor = efuse(ESP_EFUSE_PSRAM_VENDOR, 2) == 1 ? "AP_3v3" : "";
#else
  (void) package;
  info.chip = CONFIG_IDF_TARGET;
#endif
}

static const char *flash_mode_name(int mode) {
  switch (mode) {
    case SPI_FLASH_SLOWRD:
    case SPI_FLASH_FASTRD:
      return "SPI";
    case SPI_FLASH_DOUT:
      return "DOUT";
    case SPI_FLASH_DIO:
      return "DIO";
    case SPI_FLASH_QOUT:
      return "QOUT";
    case SPI_FLASH_QIO:
      return "QIO";
    default:
      return "octal";
  }
}

void read_hardware_info(HardwareInfo &info) {
  read_package(info);
  esp_chip_info_t chip{};
  esp_chip_info(&chip);
  info.revision = "v" + std::to_string(chip.revision / 100) + "." + std::to_string(chip.revision % 100);
  info.cores = chip.cores;
  info.cpu_mhz = esp_clk_cpu_freq() / 1000000;
  info.crystal_mhz = esp_clk_xtal_freq() / 1000000;
  // The size the flash chip itself reports, which may be more than the firmware was built for.
  if (esp_flash_get_physical_size(nullptr, &info.flash_size) != ESP_OK)
    info.flash_size = 0;
  if (esp_flash_read_id(nullptr, &info.flash_id) != ESP_OK)
    info.flash_id = 0;
  if (esp_flash_default_chip != nullptr)
    info.flash_mode = flash_mode_name(esp_flash_default_chip->read_mode);
#ifdef CONFIG_ESPTOOLPY_FLASHFREQ_VAL
  info.flash_mhz = CONFIG_ESPTOOLPY_FLASHFREQ_VAL;
#else
  info.flash_mhz = atoi(CONFIG_ESPTOOLPY_FLASHFREQ);
#endif
}

#else  // host build: nothing to read

void read_hardware_info(HardwareInfo &info) {}

#endif

}  // namespace riden_web
}  // namespace esphome
