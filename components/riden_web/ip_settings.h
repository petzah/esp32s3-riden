#pragma once
// A fixed IPv4 address for the dongle, chosen on the page. A wrong one would lock its owner out: WiFi is
// connected then, so the hotspot doesn't open. So a new address is on trial until a request reaches the
// dongle there, and only then stored. No ESPHome dependencies: unit-tested on the host.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace esphome {
namespace riden_web {

static const uint32_t IP_TRIAL_MS = 180000;

// Addresses with the first number in the highest byte. dns 0: none.
struct IpSettings {
  uint32_t ip{0};
  uint32_t netmask{0};
  uint32_t gateway{0};
  uint32_t dns1{0};
  uint32_t dns2{0};
};

inline bool parse_ipv4(const std::string &text, uint32_t &out) {
  uint32_t value = 0;
  size_t pos = 0;
  for (int part = 0; part < 4; part++) {
    if (part != 0 && (pos >= text.size() || text[pos++] != '.'))
      return false;
    uint32_t n = 0;
    const size_t start = pos;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9' && pos - start < 3)
      n = n * 10 + uint32_t(text[pos++] - '0');
    if (pos == start || n > 255 || (pos - start > 1 && text[start] == '0'))
      return false;
    value = value << 8 | n;
  }
  out = value;
  return pos == text.size();
}

inline std::string format_ipv4(uint32_t ip) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%u.%u.%u.%u", unsigned(ip >> 24), unsigned(ip >> 16 & 255), unsigned(ip >> 8 & 255),
           unsigned(ip & 255));
  return buf;
}

// Usable as the address of one device.
inline bool ipv4_host(uint32_t ip) {
  const uint32_t first = ip >> 24;
  return first != 0 && first != 127 && first < 224;
}

// What is wrong with these settings, or "".
inline std::string check_ip_settings(const IpSettings &s) {
  const uint32_t hosts = ~s.netmask;  // the bits that number the devices
  if ((hosts & (hosts + 1)) != 0 || hosts < 3 || s.netmask < 0xFF000000u)
    return "the netmask must be like 255.255.255.0";
  auto device = [&](uint32_t ip) { return ipv4_host(ip) && (ip & hosts) != 0 && (ip & hosts) != hosts; };
  if (!device(s.ip))
    return "the IP address can't be used for a device";
  if (!device(s.gateway) || ((s.gateway ^ s.ip) & s.netmask) != 0)
    return "the gateway must be a device in the same network as the IP address";
  if (s.gateway == s.ip)
    return "the gateway is the router: the dongle needs an IP address of its own";
  if ((s.dns1 != 0 && !ipv4_host(s.dns1)) || (s.dns2 != 0 && !ipv4_host(s.dns2)))
    return "the DNS server's address can't be used";
  return "";
}

// Stored on the dongle (erased by a factory reset). It belongs to one WiFi network: in another one the
// dongle asks for an address as usual.
struct StoredIp {
  IpSettings settings;
  char ssid[33];
  uint8_t on;
};

class StaticIp {
 public:
  void load(const StoredIp &stored) {
    this->stored_ = stored;
    this->stored_.ssid[sizeof(this->stored_.ssid) - 1] = '\0';
  }
  const StoredIp &stored() const { return this->stored_; }

  // A new address, for the network the dongle is in. Nothing is stored yet.
  void start_trial(const IpSettings &settings, const std::string &ssid, uint32_t now) {
    this->trial_ = make_(settings, ssid);
    this->trial_started_ = now;
    this->trial_applied_ = false;
  }
  void use_dhcp() { this->stored_ = this->trial_ = StoredIp{}; }

  // The dongle joined this network: the address to take there, nullptr for DHCP.
  const IpSettings *joined(const std::string &ssid) {
    this->trial_applied_ = matches_(this->trial_, ssid);
    if (this->trial_applied_)
      return &this->trial_.settings;
    return matches_(this->stored_, ssid) ? &this->stored_.settings : nullptr;
  }
  bool on(const std::string &ssid) const { return matches_(this->trial_, ssid) || matches_(this->stored_, ssid); }

  bool trial() const { return this->trial_.on != 0; }
  uint32_t trial_left_s(uint32_t now) const {
    const uint32_t passed = now - this->trial_started_;
    return this->trial() && passed < IP_TRIAL_MS ? (IP_TRIAL_MS - passed + 999) / 1000 : 0;
  }
  // A request came in over the network. True: the trial has succeeded, and stored() is to be saved.
  bool reached() {
    if (!this->trial() || !this->trial_applied_)
      return false;
    this->stored_ = this->trial_;
    this->trial_ = StoredIp{};
    return true;
  }
  // True once when nobody reached the dongle in time: it has to connect again, with the settings before.
  bool expired(uint32_t now) {
    if (!this->trial() || now - this->trial_started_ < IP_TRIAL_MS)
      return false;
    this->trial_ = StoredIp{};
    return true;
  }

 protected:
  static StoredIp make_(const IpSettings &settings, const std::string &ssid) {
    StoredIp s{};
    s.settings = settings;
    strncpy(s.ssid, ssid.c_str(), sizeof(s.ssid) - 1);
    s.on = 1;
    return s;
  }
  static bool matches_(const StoredIp &s, const std::string &ssid) { return s.on != 0 && ssid == s.ssid; }

  StoredIp stored_{};
  StoredIp trial_{};
  uint32_t trial_started_{0};
  bool trial_applied_{false};
};

}  // namespace riden_web
}  // namespace esphome
