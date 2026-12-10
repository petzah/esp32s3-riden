#include "riden_web.h"

#include <algorithm>
#include <cinttypes>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/version.h"

#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif
#ifdef USE_API
#include "esphome/components/api/api_server.h"
#endif

#ifdef USE_ESP32
#include "esphome/components/web_server_base/web_server_base.h"
#ifdef USE_CAPTIVE_PORTAL
#include "esphome/components/captive_portal/captive_portal.h"
#endif
#endif

#ifdef USE_HOST
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace esphome {
namespace riden_web {

static const char *const TAG = "riden_web";

// ---------------------------------------------------------------------------
// Transport-independent request handling
// ---------------------------------------------------------------------------

static bool match_prefix(const std::string &base, const char *url, size_t len, std::string &sub) {
  if (len < base.size() || base.compare(0, base.size(), url, base.size()) != 0)
    return false;
  sub.assign(url + base.size(), len - base.size());
  return sub.empty() || sub == "/" || sub.compare(0, 5, "/api/") == 0;
}

bool RidenWeb::match(const char *url, size_t len, std::string &sub, std::string &prefix) const {
  // The alias first: with the UI at the root, "/psu" would otherwise not match at all.
  if (match_prefix(ALIAS_PATH, url, len, sub)) {
    prefix = ALIAS_PATH;
    return true;
  }
  if (match_prefix(this->base_path_, url, len, sub)) {
    prefix = this->base_path_;
    return true;
  }
  return false;
}

void RidenWeb::dongle_info_(DongleInfo &info) {
  info.name = App.get_name().c_str();
  info.esphome_version = ESPHOME_VERSION;
#ifdef ESPHOME_PROJECT_VERSION
  info.project_name = ESPHOME_PROJECT_NAME;
  info.project_version = ESPHOME_PROJECT_VERSION;
#endif
  info.uptime_s = static_cast<uint32_t>(millis_64() / 1000);
  info.boot_id = this->boot_id_;
#ifdef USE_WIFI
  auto *wifi = wifi::global_wifi_component;
  if (wifi == nullptr)
    return;
  info.wifi_available = true;
  info.wifi_connected = wifi->is_connected();
  info.ap_active = wifi->is_ap_active();
  if (info.wifi_connected) {
    info.has_rssi = true;
    info.rssi = wifi->wifi_rssi();
    char ssid[wifi::SSID_BUFFER_SIZE];
    info.ssid = wifi->wifi_ssid_to(ssid);
    for (auto &ip : wifi->get_ip_addresses()) {
      if (ip.is_ip4()) {
        char buf[network::IP_ADDRESS_BUFFER_SIZE];
        info.ip = ip.str_to(buf);
        break;
      }
    }
  }
#endif
}

void RidenWeb::handle(bool is_post, const std::string &prefix, const std::string &sub, const ParamGetter &params,
                      HttpResponse &response) {
  if (sub.empty()) {
    // Relative API URLs in the page need the trailing slash.
    response.status = 302;
    response.location = prefix + "/";
    return;
  }
  if (sub == "/") {
    response.content_type = "text/html";
    response.static_data = this->index_data_;
    response.static_size = this->index_size_;
    return;
  }

  riden::Snapshot snap;
  this->parent_->snapshot(snap);

  DongleInfo info;
  this->dongle_info_(info);
  FirmwareInfo firmware;
  {
    LockGuard guard(this->firmware_mutex_);
    firmware = this->firmware_;
  }
  if (sub == "/api/state") {
    response.body = render_state(snap, info, firmware);
    return;
  }
  if (sub == "/api/history") {
    std::string text;
    uint32_t after = 0, limit = 0;
    if (params("after", text) && !detail::parse_uint(text, after))
      after = 0;
    if (params("limit", text) && !detail::parse_uint(text, limit))
      limit = 0;
    LockGuard guard(this->history_mutex_);
    response.body = render_history(this->history_, snap, millis(), this->history_interval_ms_, after, limit);
    return;
  }

  bool (*parser)(const ParamGetter &, const riden::Snapshot &, std::vector<Command> &, std::string &) = nullptr;
  if (sub == "/api/set") {
    parser = parse_set;
  } else if (sub == "/api/preset") {
    parser = parse_preset;
  } else if (sub == "/api/link") {
    parser = parse_link;
  }
  const bool wifi_request = sub == "/api/wifi";
  const bool firmware_request = sub == "/api/firmware";
  if (parser == nullptr && !wifi_request && !firmware_request) {
    response.status = 404;
    response.body = "{\"ok\":false,\"error\":\"not found\"}";
    return;
  }
  if (!is_post) {
    response.status = 405;
    response.body = "{\"ok\":false,\"error\":\"use POST\"}";
    return;
  }
  std::vector<Command> commands;
  std::string error;
  int status;
  if (firmware_request) {
    status = parse_firmware(params, firmware, commands, error);
  } else {
    const bool valid = wifi_request ? parse_wifi(params, info.wifi_available, commands, error)
                                    : parser(params, snap, commands, error);
    status = valid ? 200 : 400;
  }
  if (status != 200) {
    response.status = status;
    JsonWriter j;
    j.begin_object();
    j.key("ok");
    j.boolean(false);
    j.key("error");
    j.string(error.c_str());
    j.end_object();
    response.body = j.str();
    return;
  }
  this->queue_(commands);
  response.body = "{\"ok\":true}";
}

void RidenWeb::queue_(std::vector<Command> &commands) {
  LockGuard guard(this->pending_mutex_);
  for (auto &c : commands)
    this->pending_.push_back(std::move(c));
}

void RidenWeb::execute_(const Command &command) {
  switch (command.type) {
    case Command::WRITE:
      ESP_LOGD(TAG, "Web write: register %u (%u value(s))", command.reg, unsigned(command.values.size()));
      if (command.values.size() == 1) {
        this->parent_->write_register(command.reg, command.values[0]);
      } else {
        this->parent_->write_registers(command.reg, command.values);
      }
      break;
    case Command::SYNC_CLOCK:
      this->parent_->sync_clock();
      break;
    case Command::SET_LINK:
      this->parent_->set_link_settings(command.address, command.baud_rate);
      break;
    case Command::RESET_LINK:
      this->parent_->reset_link_settings();
      break;
    case Command::SET_INTERVAL:
      this->parent_->set_poll_interval(command.interval_ms);
      break;
    case Command::SET_HA_REPORT:
      this->parent_->set_ha_report_interval(command.report_s);
      break;
    case Command::SET_RELEASED_CHECK:
      this->parent_->set_released_check(command.report_s);
      break;
    case Command::SET_REMOTE:
      this->parent_->set_remote_control(command.flag);
      break;
    case Command::FW_CHECK:
#ifdef USE_UPDATE
      if (this->update_ != nullptr) {
        ESP_LOGI(TAG, "Web: checking for a firmware update");
        this->update_->check();
      }
#endif
      break;
    case Command::FW_INSTALL:
#ifdef USE_UPDATE
      if (this->update_ != nullptr) {
        ESP_LOGI(TAG, "Web: installing firmware %s", this->update_->update_info.latest_version.c_str());
        this->update_->perform(false);
      }
#endif
      break;
    case Command::SET_WIFI:
#ifdef USE_WIFI
      ESP_LOGI(TAG, "Saving WiFi network '%s' and reconnecting", command.ssid.c_str());
      wifi::global_wifi_component->save_wifi_sta(command.ssid, command.password);
#endif
      break;
  }
}

// Copies what the web UI shows about firmware updates and HA pairing, for the HTTP task.
void RidenWeb::refresh_firmware_() {
  FirmwareInfo fw;
#ifdef ESPHOME_PROJECT_VERSION
  fw.current = ESPHOME_PROJECT_VERSION;
#else
  fw.current = ESPHOME_VERSION;
#endif
#ifdef USE_UPDATE
  if (this->update_ != nullptr) {
    const auto &u = this->update_->update_info;
    fw.updates = true;
    fw.state = static_cast<uint8_t>(this->update_->state);
    fw.has_progress = u.has_progress;
    fw.progress = u.progress;
    fw.latest = u.latest_version;
    fw.release_url = u.release_url;
    fw.summary = u.summary;
    // The update entity flags any other version; offer only newer ones (older firmware
    // would be refused anyway: downgrade protection).
    if (fw.state == FirmwareInfo::AVAILABLE && !detail::version_newer(fw.latest.c_str(), fw.current.c_str()))
      fw.state = FirmwareInfo::NONE;
  }
#endif
#if defined(USE_API) && defined(USE_API_NOISE)
  if (api::global_api_server != nullptr) {
    fw.encryption = true;
    fw.ha_paired = api::global_api_server->get_noise_ctx().has_psk();
  }
#endif
  LockGuard guard(this->firmware_mutex_);
#ifdef USE_UPDATE
  // The update entity flags an error when it can't fetch the manifest (and clears it after a
  // good check); after a failed install the flag is about that instead.
  if (this->update_component_ != nullptr) {
    const bool error = this->update_component_->status_has_error();
    if (!error)
      this->install_failed_ = false;
    fw.check_failed = error && !this->install_failed_;
  }
#endif
  if (this->ota_active_) {
    // Any firmware upload (button, HA, ESPHome OTA): keep the progress the OTA listener reports.
    fw.state = FirmwareInfo::INSTALLING;
    fw.has_progress = this->firmware_.has_progress;
    fw.progress = this->firmware_.progress;
  }
  this->firmware_ = std::move(fw);
}

#ifdef USE_OTA_STATE_LISTENER
void RidenWeb::on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *comp) {
  LockGuard guard(this->firmware_mutex_);
  switch (state) {
    case ota::OTA_STARTED:
    case ota::OTA_IN_PROGRESS:
    case ota::OTA_COMPLETED:  // the dongle restarts right after this
      this->ota_active_ = true;
      this->install_failed_ = false;
      this->firmware_.state = FirmwareInfo::INSTALLING;
      this->firmware_.has_progress = true;
      this->firmware_.progress = state == ota::OTA_COMPLETED ? 100.0f : progress;
      break;
    default:  // aborted or failed: the next refresh shows the update entity's state again
      this->ota_active_ = false;
      this->install_failed_ = true;
      this->firmware_.has_progress = false;
      this->last_firmware_refresh_ = 0;
      break;
  }
}
#endif

void RidenWeb::init_history_() {
  if (this->history_interval_ms_ == 0 || this->history_samples_ == 0)
    return;
  LockGuard guard(this->history_mutex_);
  this->history_.init(this->history_samples_);
  this->last_sample_ms_ = millis();
}

// Once a second, add the current readings to the bucket; once per history interval,
// store the bucket as one sample. Nothing is recorded while the PSU is offline or the
// keypad is released, so those times stay gaps.
void RidenWeb::record_history_() {
  if (this->history_.capacity() == 0)
    return;
  const uint32_t now = millis();
  auto *psu = this->parent_;
  if (now - this->last_reading_ms_ >= std::min<uint32_t>(1000, this->history_interval_ms_)) {
    this->last_reading_ms_ = now;
    if (psu->is_online() && psu->is_model_detected() && psu->is_remote_control() &&
        psu->has_register(riden::reg::V_OUT) && psu->has_register(riden::reg::V_IN)) {
      this->bucket_.add(psu->get_register(riden::reg::V_OUT), psu->get_register(riden::reg::I_OUT),
                        riden::combine32(psu->get_register(riden::reg::P_OUT_HI), psu->get_register(riden::reg::P_OUT_LO)),
                        psu->get_register(riden::reg::V_IN));
    }
  }
  if (now - this->last_sample_ms_ < this->history_interval_ms_)
    return;
  this->last_sample_ms_ = now;
  if (this->bucket_.empty())
    return;
  const HistorySample sample = this->bucket_.take(
      now, riden::combine32(psu->get_register(riden::reg::AH_HI), psu->get_register(riden::reg::AH_LO)),
      riden::combine32(psu->get_register(riden::reg::WH_HI), psu->get_register(riden::reg::WH_LO)),
      history_temperature(psu->get_register(riden::reg::TEMP_INT_SIGN), psu->get_register(riden::reg::TEMP_INT_VALUE)),
      psu->has_register(riden::reg::TEMP_EXT_VALUE)
          ? history_temperature(psu->get_register(riden::reg::TEMP_EXT_SIGN),
                                psu->get_register(riden::reg::TEMP_EXT_VALUE))
          : HISTORY_NO_TEMP);
  LockGuard guard(this->history_mutex_);
  this->history_.push(sample);
}

void RidenWeb::loop() {
#ifdef USE_HOST
  this->host_server_poll_();
#endif
  this->record_history_();
  const uint32_t now = millis();
  if (this->last_firmware_refresh_ == 0 || now - this->last_firmware_refresh_ >= 1000) {
    this->last_firmware_refresh_ = now != 0 ? now : 1;
    this->refresh_firmware_();
  }
  std::vector<Command> commands;
  {
    LockGuard guard(this->pending_mutex_);
    if (this->pending_.empty())
      return;
    commands.swap(this->pending_);
  }
  for (const auto &c : commands)
    this->execute_(c);
}

void RidenWeb::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Riden web UI:\n"
                "  Path: %s/ (also %s/)\n"
                "  Authentication: %s\n"
                "  History (RAM): %u samples, every %" PRIu32 " ms",
                this->base_path_.c_str(), ALIAS_PATH, this->username_ != nullptr ? "yes" : "no",
                unsigned(this->history_.capacity()), this->history_interval_ms_);
#ifdef USE_HOST
  ESP_LOGCONFIG(TAG, "  Port: %u", this->port_);
#endif
#ifdef ESPHOME_PROJECT_VERSION
  ESP_LOGCONFIG(TAG, "  Release: %s %s", ESPHOME_PROJECT_NAME, ESPHOME_PROJECT_VERSION);
#endif
}

// ---------------------------------------------------------------------------
// ESP32: plug into ESPHome's shared web server
// ---------------------------------------------------------------------------
#ifdef USE_ESP32

class RidenWebHandler : public AsyncWebHandler {
 public:
  explicit RidenWebHandler(RidenWeb *web) : web_(web) {}

  bool canHandle(AsyncWebServerRequest *request) const override {
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    StringRef url = request->url_to(url_buf);
    std::string sub, prefix;
    if (!this->web_->match(url.c_str(), url.size(), sub, prefix))
      return false;
#ifdef USE_CAPTIVE_PORTAL
    // While the fallback AP is up, the WiFi setup portal owns the root (it must answer
    // every URL to trigger the phone's sign-in popup); the UI stays at /psu/.
    if (prefix.empty() && captive_portal::global_captive_portal != nullptr &&
        captive_portal::global_captive_portal->is_active())
      return false;
#endif
    return true;
  }

  // Origin and login checks are done by web_server_base's guard (see setup()).
  void handleRequest(AsyncWebServerRequest *request) override {
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    StringRef url = request->url_to(url_buf);
    std::string sub, prefix;
    this->web_->match(url.c_str(), url.size(), sub, prefix);

    ParamGetter params = [request](const char *name, std::string &value) {
      if (!request->hasArg(name))
        return false;
      value = request->arg(name);
      return true;
    };
    HttpResponse resp;
    this->web_->handle(request->method() == HTTP_POST, prefix, sub, params, resp);

    if (!resp.location.empty()) {
      request->redirect(resp.location);
      return;
    }
    AsyncWebServerResponse *out;
    if (resp.static_data != nullptr) {
      out = request->beginResponse(resp.status, resp.content_type, resp.static_data, resp.static_size);
      out->addHeader("Content-Encoding", "gzip");
    } else {
      out = request->beginResponse(resp.status, resp.content_type, resp.body);
      out->addHeader("Cache-Control", "no-store");
    }
    request->send(out);
  }

 protected:
  RidenWeb *web_;
};

void RidenWeb::setup() {
  this->boot_id_ = random_uint32() & 0x7FFFFFFF;  // fits a JSON number on every client
  this->init_history_();
#ifdef USE_OTA_STATE_LISTENER
  ota::get_global_ota_callback()->add_global_state_listener(this);
#endif
  auto *base = web_server_base::global_web_server_base;
#ifdef USE_WEBSERVER_AUTH
  if (this->username_ != nullptr) {
    base->set_auth_username(this->username_);
    base->set_auth_password(this->password_);
  }
#endif
  // add_handler() applies ESPHome's origin check (blocks cross-site POSTs) and web_server auth.
  // Registered now, ahead of the captive portal's handler; first match wins.
  base->add_handler(new RidenWebHandler(this));  // NOLINT(cppcoreguidelines-owning-memory)
  // Start listening once the network stack is up (WiFi sets up after us).
  this->defer([base]() { base->init(); });
}

#endif  // USE_ESP32

// ---------------------------------------------------------------------------
// Host (Linux) build: tiny blocking HTTP/1.0 server, for tests only
// ---------------------------------------------------------------------------
#ifdef USE_HOST

void RidenWeb::setup() {
  this->boot_id_ = random_uint32() & 0x7FFFFFFF;  // fits a JSON number on every client
  this->init_history_();
#ifdef USE_OTA_STATE_LISTENER
  ota::get_global_ota_callback()->add_global_state_listener(this);
#endif
  // CLOEXEC: a host OTA re-execs the binary, which must be able to listen again.
  this->listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  int one = 1;
  setsockopt(this->listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(this->port_);
  if (::bind(this->listen_fd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
      ::listen(this->listen_fd_, 4) != 0) {
    ESP_LOGE(TAG, "Cannot listen on port %u", this->port_);
    this->mark_failed();
    return;
  }
  fcntl(this->listen_fd_, F_SETFL, O_NONBLOCK);
}

static std::string url_decode(const std::string &in) {
  std::string out;
  for (size_t i = 0; i < in.size(); i++) {
    if (in[i] == '%' && i + 2 < in.size()) {
      out += static_cast<char>(strtol(in.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else {
      out += in[i] == '+' ? ' ' : in[i];
    }
  }
  return out;
}

void RidenWeb::host_server_poll_() {
  int fd = ::accept(this->listen_fd_, nullptr, nullptr);
  if (fd < 0)
    return;
  timeval tv{0, 200000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  std::string req;
  char buf[1024];
  while (req.find("\r\n\r\n") == std::string::npos && req.size() < 8192) {
    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    if (n <= 0)
      break;
    req.append(buf, n);
  }
  size_t sp1 = req.find(' ');
  size_t sp2 = sp1 == std::string::npos ? std::string::npos : req.find(' ', sp1 + 1);
  if (sp2 == std::string::npos) {
    ::close(fd);
    return;
  }
  bool is_post = req.compare(0, sp1, "POST") == 0;
  std::string target = req.substr(sp1 + 1, sp2 - sp1 - 1);
  size_t q = target.find('?');
  std::string path = url_decode(target.substr(0, q));
  std::string query = q == std::string::npos ? "" : target.substr(q + 1);

  ParamGetter params = [&query](const char *name, std::string &value) {
    size_t pos = 0;
    while (pos <= query.size()) {
      size_t amp = query.find('&', pos);
      std::string part = query.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
      size_t eq = part.find('=');
      if (url_decode(part.substr(0, eq)) == name) {
        value = eq == std::string::npos ? "" : url_decode(part.substr(eq + 1));
        return true;
      }
      if (amp == std::string::npos)
        break;
      pos = amp + 1;
    }
    return false;
  };

  HttpResponse resp;
  std::string sub, prefix;
  if (this->match(path.c_str(), path.size(), sub, prefix)) {
    this->handle(is_post, prefix, sub, params, resp);
  } else {
    resp.status = 404;
    resp.body = "not found";
  }
  std::string head = "HTTP/1.0 " + std::to_string(resp.status) + " X\r\nConnection: close\r\n";
  if (!resp.location.empty())
    head += "Location: " + resp.location + "\r\n";
  const char *data = resp.body.data();
  size_t size = resp.body.size();
  if (resp.static_data != nullptr) {
    head += "Content-Encoding: gzip\r\n";
    data = reinterpret_cast<const char *>(resp.static_data);
    size = resp.static_size;
  }
  head += std::string("Content-Type: ") + resp.content_type + "\r\nContent-Length: " + std::to_string(size) + "\r\n\r\n";
  ::send(fd, head.data(), head.size(), MSG_NOSIGNAL);
  ::send(fd, data, size, MSG_NOSIGNAL);
  ::close(fd);
}

#endif  // USE_HOST

}  // namespace riden_web
}  // namespace esphome
