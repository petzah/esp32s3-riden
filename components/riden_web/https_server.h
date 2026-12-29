#pragma once

#include "esphome/core/defines.h"
#ifdef USE_RIDEN_WEB_HTTPS

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/web_server_idf/web_server_idf.h"

#include "dongle_cert.h"

namespace esphome {
namespace riden_web {

class TlsWebServer;

// Port 443 next to ESPHome's HTTP server: the same requests, with a certificate of the dongle's own authority
// (dongle_cert.h). The keys are made on the first start with a network and stay in the dongle's flash; a factory reset
// erases them. All calls come from the main loop, unless noted.
class HttpsServer {
 public:
  // handler: gets every request. vendor: PEM of the authority that may endorse dongles, nullptr: none.
  void setup(AsyncWebHandler *handler, const char *vendor);
  // connected: a network (not only the dongle's hotspot) is up.
  void loop(uint32_t now, bool connected);
  bool running() const { return this->running_; }  // any task

  // For the page and the API (any task). Empty until the authority has been made.
  std::string authority_pem();
  std::string fingerprint();
  bool endorsed();
  // Stores the authority's certificate signed by the vendor. False: it isn't one for this dongle.
  bool endorse(const std::string &pem);

 protected:
  struct Identity {
    cert::Bytes authority_key;
    cert::Bytes authority;
    cert::Bytes endorsed;  // the authority's certificate signed by the vendor, else empty
    cert::Bytes server_key;
    cert::Bytes server;
  };
  // Making keys takes a second or two: on a task of its own.
  struct Work {
    Identity identity;
    std::string host;
    std::vector<cert::Ipv4> addresses;
    time_t from;
    std::atomic<bool> done{false};
  };
  static void work_task_(void *arg);

  void load_();
  void save_authority_();
  void save_server_();
  void start_();

  AsyncWebHandler *handler_{nullptr};
  cert::Bytes vendor_;
  std::string host_;
  TlsWebServer *server_{nullptr};
  std::atomic<bool> running_{false};
  std::unique_ptr<Work> work_;
  std::vector<cert::Ipv4> checked_;  // the addresses the certificate was last checked against
  uint32_t last_check_ms_{0};
  uint32_t last_poll_ms_{0};
  uint32_t retry_ms_{0};  // 0: no failed attempt

  Mutex mutex_;  // identity_, fingerprint_, endorsement_new_
  Identity identity_;
  std::string fingerprint_;
  bool endorsement_new_{false};
  ESPPreferenceObject authority_pref_;
  ESPPreferenceObject server_pref_;
};

}  // namespace riden_web
}  // namespace esphome
#endif
