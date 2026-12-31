// When and where the dongle looks for a new release, and what it says about itself. Framework-independent and
// unit-testable (tests/test_web_api.cpp). The other side is the update server in cloudflare/.
//
// Checks go to the project's update server, which counts them and passes on the latest release from GitHub. If it
// fails, the dongle asks GitHub directly. What is sent is generic: no serial number, MAC address, name or ID.
#pragma once

#include <cstdint>
#include <string>

namespace esphome {
namespace riden_web {

enum class CheckReason : uint8_t { START, TIMER, BUTTON, RETRY };

inline const char *check_reason_name(CheckReason reason) {
  switch (reason) {
    case CheckReason::START:
      return "start";
    case CheckReason::TIMER:
      return "timer";
    case CheckReason::BUTTON:
      return "button";
    default:
      return "retry";
  }
}

// Everything a check says. Empty: left out.
struct UpdateReport {
  std::string from{};         // the running version
  std::string board{};        // "xiao-c6"
  std::string model{};        // of the PSU: "RD6030", or "unknown"
  std::string psu_version{};  // the PSU's own firmware: "1.47", or "unknown"
  std::string signal{};       // of the WiFi: good, fair, poor
  std::string memory{};       // the lowest free memory: ok, low, critical
  std::string ha{};           // paired with Home Assistant: yes, no
  // About the last start, so only until the server has heard them once:
  std::string reset{};   // normal, crash, watchdog, power
  std::string result{};  // of the last installation: ok, failed
};

inline const char *signal_level(int rssi) { return rssi >= -67 ? "good" : rssi >= -75 ? "fair" : "poor"; }
inline const char *memory_level(uint32_t lowest_free) {
  return lowest_free >= 40000 ? "ok" : lowest_free >= 20000 ? "low" : "critical";
}

// Address of the manifest on the update server.
inline std::string update_check_url(const std::string &server, const UpdateReport &report, CheckReason reason) {
  std::string url = server + "/v1/manifest";
  char separator = '?';
  auto add = [&](const char *name, const std::string &value) {
    if (value.empty())
      return;
    url += separator;
    url += name;
    url += '=';
    for (char c : value) {
      const bool plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-';
      url += plain ? c : '_';
    }
    separator = '&';
  };
  add("from", report.from);
  add("board", report.board);
  add("model", report.model);
  add("psu", report.psu_version);
  add("why", check_reason_name(reason));
  add("signal", report.signal);
  add("mem", report.memory);
  add("ha", report.ha);
  add("reset", report.reset);
  add("update", report.result);
  return url;
}

// Whether an address (e.g. the firmware's, from a manifest) is on the update server.
inline bool on_update_server(const std::string &server, const std::string &url) {
  return !server.empty() && url.compare(0, server.size() + 4, server + "/v1/") == 0;
}

// Looks for a new release again soon after a failed check, not only at the next regular one.
// After the last retry it is left to that, so a dongle without internet access doesn't keep trying.
class UpdateRetry {
 public:
  // Call regularly; `failed`: the last check failed. True when it is time to check again.
  bool poll(bool failed, uint32_t now_ms, uint32_t minute_ms = 60000) {
    if (!failed) {
      this->tries_ = 0;
      this->waiting_ = false;
      return false;
    }
    if (this->tries_ >= sizeof(DELAYS_MIN) / sizeof(DELAYS_MIN[0]))
      return false;
    if (!this->waiting_) {
      this->waiting_ = true;
      this->since_ = now_ms;
    }
    if (now_ms - this->since_ < DELAYS_MIN[this->tries_] * minute_ms)
      return false;
    this->tries_++;
    this->since_ = now_ms;
    return true;
  }
  uint8_t tries() const { return this->tries_; }

 private:
  static constexpr uint32_t DELAYS_MIN[] = {5, 15, 60};
  uint8_t tries_{0};
  bool waiting_{false};
  uint32_t since_{0};
};

struct UpdateCheck {
  CheckReason reason;
  bool direct;  // ask GitHub, not the update server
};

// The checks the dongle makes by itself: 10 s after it has a network, then every `interval_ms`, and the retries.
class UpdateSchedule {
 public:
  // interval_ms 0: no regular checks. `minute_ms` is shorter in tests.
  void configure(uint32_t interval_ms, uint32_t minute_ms = 60000) {
    this->interval_ms_ = interval_ms;
    this->minute_ms_ = minute_ms;
  }
  // The owner's choice. Off: the dongle never asks by itself.
  void set_automatic(bool automatic) { this->automatic_ = automatic; }
  bool is_automatic() const { return this->automatic_; }

  // Call regularly. True when it is time for a check, which `check` describes. `failed`: the last one failed.
  bool poll(bool connected, bool failed, uint32_t now_ms, UpdateCheck &check) {
    if (!this->automatic_ || !connected) {
      this->connected_ = false;
      return false;
    }
    if (!this->connected_) {
      this->connected_ = true;
      this->connected_ms_ = now_ms;
    }
    if (this->interval_ms_ != 0) {
      const bool due = this->started_ ? now_ms - this->last_ms_ >= this->interval_ms_
                                      : now_ms - this->connected_ms_ >= this->minute_ms_ / 6;
      if (due) {
        check = {this->started_ ? CheckReason::TIMER : CheckReason::START, false};
        this->started_ = true;
        this->last_ms_ = now_ms;
        return true;
      }
    }
    if (this->retry_.poll(failed, now_ms, this->minute_ms_)) {
      // GitHub first: the update server may be what failed. Then in turns.
      check = {CheckReason::RETRY, this->retry_.tries() % 2 == 1};
      return true;
    }
    return false;
  }
  // The owner asks for a check. With the automatic ones off, it isn't counted either.
  UpdateCheck button() const { return {CheckReason::BUTTON, !this->automatic_}; }

 private:
  UpdateRetry retry_;
  uint32_t interval_ms_{0};
  uint32_t minute_ms_{60000};
  uint32_t connected_ms_{0};
  uint32_t last_ms_{0};
  bool automatic_{true};
  bool connected_{false};
  bool started_{false};
};

// The last installation started by the update button or Home Assistant, kept over the restart.
struct StoredInstall {
  enum State : uint8_t { NONE = 0, STARTED = 1, FAILED = 2 };
  uint8_t state{NONE};
  char target[23]{};
};

// "ok", "failed" or "" (none). After the start: an installation that had begun has worked if its version runs now.
inline const char *install_result(const StoredInstall &install, const std::string &running) {
  if (install.state == StoredInstall::STARTED && running == install.target)
    return "ok";
  return install.state == StoredInstall::NONE ? "" : "failed";
}

}  // namespace riden_web
}  // namespace esphome
