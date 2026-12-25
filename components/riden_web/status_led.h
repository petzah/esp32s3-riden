// What the status LED shows. Green is good, red is bad; each board's YAML turns it into light.
// Framework-independent; host unit-testable.
#pragma once

namespace esphome {
namespace riden_web {

enum class StatusLed {
  NO_NETWORK,  // red: no WiFi, the setup hotspot is up
  CONNECTING,  // red, blinking: trying to connect to WiFi
  NO_PSU,      // blue: on the network, but the PSU doesn't answer
  RELEASED,    // green: on the network, keypad released (the PSU isn't polled)
  ACTIVE,      // green, blinking: on the network and talking to the PSU
};

// The own hotspot (with the user's password) is a network like any other: it is meant for use
// without WiFi. `not_responding`: the PSU was asked and didn't answer; while the keypad is
// released that is only known with the PSU check on.
inline StatusLed status_led(bool wifi_connected, bool hotspot_active, bool own_hotspot, bool remote_control,
                            bool psu_online, bool not_responding) {
  if (!wifi_connected && !(hotspot_active && own_hotspot))
    return hotspot_active ? StatusLed::NO_NETWORK : StatusLed::CONNECTING;
  if (remote_control)
    return psu_online ? StatusLed::ACTIVE : StatusLed::NO_PSU;
  return not_responding ? StatusLed::NO_PSU : StatusLed::RELEASED;
}

// What a colour LED shows, in words (the web page tells it, so a wrong colour can be recognised).
inline const char *status_led_name(StatusLed led) {
  switch (led) {
    case StatusLed::NO_NETWORK:
      return "red";
    case StatusLed::CONNECTING:
      return "red, blinking";
    case StatusLed::NO_PSU:
      return "blue";
    case StatusLed::RELEASED:
      return "green";
    case StatusLed::ACTIVE:
      return "green, blinking";
  }
  return "";
}

}  // namespace riden_web
}  // namespace esphome
