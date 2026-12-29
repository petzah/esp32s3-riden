#include "https_server.h"
#ifdef USE_RIDEN_WEB_HTTPS

#include <algorithm>
#include <cstring>

#include <esp_https_server.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "esphome/components/network/util.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"

namespace esphome {
namespace riden_web {

static const char *const TAG = "riden_web.https";

// A browser opens several connections at once; each takes 10 to 20 KB while it is open. The one used least is closed for a
// new one.
static const uint16_t MAX_CONNECTIONS = 3;
static const uint32_t CHECK_INTERVAL_MS = 3600 * 1000;
static const uint32_t RETRY_INTERVAL_MS = 60 * 1000;
static const uint32_t WORK_STACK_SIZE = 8192;
// Always covered too, so a certificate made at home also fits the dongle's hotspot.
static const cert::Ipv4 HOTSPOT_ADDRESS{192, 168, 4, 1};

// Stored on the dongle (erased by a factory reset).
struct StoredAuthority {
  char host[40];
  uint16_t key_size, authority_size, endorsed_size;
  uint8_t key[128];
  uint8_t authority[800];
  uint8_t endorsed[900];
};
struct StoredServer {
  uint16_t key_size, server_size;
  uint8_t key[128];
  uint8_t server[700];
};

template<size_t N> static bool put(uint8_t (&to)[N], uint16_t &size, const cert::Bytes &from) {
  if (from.size() > N)
    return false;
  size = from.size();
  if (!from.empty())
    memcpy(to, from.data(), from.size());
  return true;
}
template<size_t N> static cert::Bytes get(const uint8_t (&from)[N], uint16_t size) {
  return size <= N ? cert::Bytes(from, from + size) : cert::Bytes();
}

// Real random numbers: the radio is on whenever keys are made (they wait for the network).
static int random_source(void *, unsigned char *out, size_t size) {
  esp_fill_random(out, size);
  return 0;
}

// ESPHome's web server with TLS in front. Requests take ESPHome's own way from the handlers on.
class TlsWebServer : public AsyncWebServer {
 public:
  TlsWebServer() : AsyncWebServer(443) {}

  bool start(const std::string &chain_pem, const cert::Bytes &key) {
    this->stop();
    httpd_ssl_config_t config = HTTPD_SSL_CONFIG_DEFAULT();
    config.servercert = reinterpret_cast<const uint8_t *>(chain_pem.c_str());
    config.servercert_len = chain_pem.size() + 1;
    config.prvtkey_pem = key.data();
    config.prvtkey_len = key.size();
    config.tls_handshake_timeout_ms = 5000;  // other clients wait meanwhile
    config.httpd.max_open_sockets = MAX_CONNECTIONS;
    config.httpd.lru_purge_enable = true;
    // A client that vanished (WiFi lost, phone asleep) would keep its connection's memory: closed after 25 s.
    config.httpd.keep_alive_enable = true;
    config.httpd.keep_alive_idle = 10;
    config.httpd.keep_alive_interval = 5;
    config.httpd.keep_alive_count = 3;
    config.httpd.uri_match_fn = [](const char *, const char *, size_t) { return true; };
    const esp_err_t err = httpd_ssl_start(&this->server_, &config);
    if (err != ESP_OK) {
      ESP_LOGW(TAG, "HTTPS could not start: %s", esp_err_to_name(err));
      this->server_ = nullptr;
      return false;
    }
    this->route_(HTTP_GET, AsyncWebServer::request_handler);
    this->route_(HTTP_POST, AsyncWebServer::request_post_handler);
    this->route_(HTTP_OPTIONS, AsyncWebServer::request_handler);
    return true;
  }
  void stop() {
    if (this->server_ != nullptr)
      httpd_ssl_stop(this->server_);
    this->server_ = nullptr;
  }

 protected:
  void route_(httpd_method_t method, esp_err_t (*handler)(httpd_req_t *)) {
    httpd_uri_t uri{};
    uri.uri = "";
    uri.method = method;
    uri.handler = handler;
    uri.user_ctx = static_cast<AsyncWebServer *>(this);
    httpd_register_uri_handler(this->server_, &uri);
  }
};

static std::vector<cert::Ipv4> current_addresses() {
  std::vector<cert::Ipv4> out{HOTSPOT_ADDRESS};
  for (auto &ip : network::get_ip_addresses()) {
    if (!ip.is_set() || !ip.is_ip4())
      continue;
    char buf[network::IP_ADDRESS_BUFFER_SIZE];
    unsigned a, b, c, d;
    if (sscanf(ip.str_to(buf), "%u.%u.%u.%u", &a, &b, &c, &d) != 4)
      continue;
    const cert::Ipv4 address{uint8_t(a), uint8_t(b), uint8_t(c), uint8_t(d)};
    if (address != HOTSPOT_ADDRESS)
      out.push_back(address);
  }
  return out;
}

// The dongle gets the time from Home Assistant, so maybe never. It is at least the day the firmware was built, which
// also renews an old certificate with a firmware update.
static time_t current_time() { return std::max<time_t>(::time(nullptr), App.get_build_time()); }

void HttpsServer::setup(AsyncWebHandler *handler, const char *vendor) {
  this->handler_ = handler;
  this->host_ = App.get_name().c_str();
  if (vendor != nullptr)
    this->vendor_ = cert::parse(reinterpret_cast<const uint8_t *>(vendor), strlen(vendor));
  this->load_();
}

void HttpsServer::load_() {
  this->authority_pref_ = global_preferences->make_preference<StoredAuthority>(fnv1_hash("riden_authority_v1"));
  this->server_pref_ = global_preferences->make_preference<StoredServer>(fnv1_hash("riden_certificate_v1"));
  auto authority = std::make_unique<StoredAuthority>();
  auto server = std::make_unique<StoredServer>();
  // An authority for another name is useless (it is limited to its name): made again.
  if (!this->authority_pref_.load(authority.get()) || strncmp(authority->host, this->host_.c_str(), sizeof(authority->host)) != 0)
    return;
  LockGuard guard(this->mutex_);
  this->identity_.authority_key = get(authority->key, authority->key_size);
  this->identity_.authority = get(authority->authority, authority->authority_size);
  this->identity_.endorsed = get(authority->endorsed, authority->endorsed_size);
  this->fingerprint_ = cert::fingerprint(this->identity_.authority);
  if (this->server_pref_.load(server.get())) {
    this->identity_.server_key = get(server->key, server->key_size);
    this->identity_.server = get(server->server, server->server_size);
  }
}

void HttpsServer::save_authority_() {
  auto stored = std::make_unique<StoredAuthority>();
  strncpy(stored->host, this->host_.c_str(), sizeof(stored->host) - 1);
  if (put(stored->key, stored->key_size, this->identity_.authority_key) &&
      put(stored->authority, stored->authority_size, this->identity_.authority) &&
      put(stored->endorsed, stored->endorsed_size, this->identity_.endorsed)) {
    this->authority_pref_.save(stored.get());
  } else {
    ESP_LOGE(TAG, "The authority doesn't fit its place in flash");
  }
}

void HttpsServer::save_server_() {
  auto stored = std::make_unique<StoredServer>();
  if (put(stored->key, stored->key_size, this->identity_.server_key) &&
      put(stored->server, stored->server_size, this->identity_.server)) {
    this->server_pref_.save(stored.get());
  } else {
    ESP_LOGE(TAG, "The certificate doesn't fit its place in flash");
  }
}

void HttpsServer::work_task_(void *arg) {
  auto &work = *static_cast<Work *>(arg);
  Identity &id = work.identity;
  if (id.authority_key.empty() || id.authority.empty()) {
    id = Identity{};
    id.authority_key = cert::make_key(random_source);
    id.authority = cert::make_authority(id.authority_key, work.host, work.from, random_source);
  }
  if (id.server_key.empty())
    id.server_key = cert::make_key(random_source);
  id.server = cert::make_server(id.authority_key, id.server_key, work.host, work.addresses, work.from, random_source);
  ESP_LOGD(TAG, "Certificates made, stack left: %u", unsigned(uxTaskGetStackHighWaterMark(nullptr)));
  work.done = true;
  vTaskDelete(nullptr);
}

void HttpsServer::start_() {
  std::string chain;
  cert::Bytes key;
  {
    LockGuard guard(this->mutex_);
    // With the authority, so a client that doesn't know it yet can show or remember it.
    chain = cert::to_pem(this->identity_.server) +
            cert::to_pem(this->identity_.endorsed.empty() ? this->identity_.authority : this->identity_.endorsed);
    key = this->identity_.server_key;
  }
  if (this->server_ == nullptr) {
    this->server_ = new TlsWebServer();  // NOLINT(cppcoreguidelines-owning-memory): for good, like ESPHome's
    this->server_->addHandler(this->handler_);
  }
  this->running_ = this->server_->start(chain, key);
  if (this->running_)
    ESP_LOGI(TAG, "Listening on port 443, authority SHA-256 %s", this->fingerprint_.c_str());
}

void HttpsServer::loop(uint32_t now, bool connected) {
  if (this->work_ != nullptr) {
    if (!this->work_->done)
      return;
    const std::unique_ptr<Work> work = std::move(this->work_);
    if (work->identity.server.empty() || work->identity.authority.empty()) {
      ESP_LOGE(TAG, "The certificate could not be made");
      this->retry_ms_ = now | 1;
      return;
    }
    {
      LockGuard guard(this->mutex_);
      const bool new_authority = this->identity_.authority != work->identity.authority;
      if (!new_authority)
        work->identity.endorsed = this->identity_.endorsed;  // may have arrived meanwhile
      this->identity_ = std::move(work->identity);
      this->fingerprint_ = cert::fingerprint(this->identity_.authority);
      if (new_authority)
        this->save_authority_();
      this->save_server_();
    }
    global_preferences->sync();
    this->start_();
    this->retry_ms_ = this->running_ ? 0 : now | 1;
    return;
  }
  bool restart = false;
  {
    LockGuard guard(this->mutex_);
    if (this->endorsement_new_) {
      this->endorsement_new_ = false;
      this->save_authority_();
      restart = true;
    }
  }
  if (restart) {
    global_preferences->sync();
    if (this->running_)
      this->start_();
  }
  if (!connected || now - this->last_poll_ms_ < 1000 || (this->retry_ms_ != 0 && now - this->retry_ms_ < RETRY_INTERVAL_MS))
    return;
  this->last_poll_ms_ = now;
  auto addresses = current_addresses();
  if (addresses.size() < 2)
    return;  // connected, but no IPv4 address yet
  if (this->running_ && addresses == this->checked_ && now - this->last_check_ms_ < CHECK_INTERVAL_MS)
    return;
  this->checked_ = addresses;
  this->last_check_ms_ = now;
  const time_t time = current_time();
  // The main loop is the only one that changes the certificates, so reading them here needs no lock.
  if (!cert::needs_renewal(this->identity_.server, addresses, time)) {
    if (!this->running_) {
      this->start_();
      this->retry_ms_ = this->running_ ? 0 : now | 1;
    }
    return;
  }
  ESP_LOGI(TAG, "Making a certificate for %s", this->host_.c_str());
  this->work_ = std::make_unique<Work>();
  this->work_->identity = this->identity_;
  this->work_->host = this->host_;
  this->work_->addresses = std::move(addresses);
  this->work_->from = time - 86400;  // a day earlier: clocks differ
  if (xTaskCreate(HttpsServer::work_task_, "riden_cert", WORK_STACK_SIZE, this->work_.get(), 1, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "No memory to make a certificate");
    this->work_.reset();
    this->retry_ms_ = now | 1;
  }
}

std::string HttpsServer::authority_pem() {
  LockGuard guard(this->mutex_);
  return this->identity_.authority.empty() ? std::string() : cert::to_pem(this->identity_.authority);
}

std::string HttpsServer::fingerprint() {
  LockGuard guard(this->mutex_);
  return this->fingerprint_;
}

bool HttpsServer::endorsed() {
  LockGuard guard(this->mutex_);
  return !this->identity_.endorsed.empty();
}

bool HttpsServer::endorse(const std::string &pem) {
  const cert::Bytes candidate = cert::parse(reinterpret_cast<const uint8_t *>(pem.data()), pem.size());
  cert::Bytes authority;
  {
    LockGuard guard(this->mutex_);
    authority = this->identity_.authority;
  }
  if (candidate.empty() || candidate.size() > sizeof(StoredAuthority::endorsed) ||
      !cert::is_endorsed(candidate, authority, this->vendor_))
    return false;
  LockGuard guard(this->mutex_);
  if (this->identity_.authority != authority)
    return false;
  this->identity_.endorsed = candidate;
  this->endorsement_new_ = true;
  return true;
}

}  // namespace riden_web
}  // namespace esphome
#endif
