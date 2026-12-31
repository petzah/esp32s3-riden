#include "riden_web.h"

#include <algorithm>
#include <cstring>
#include <cinttypes>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/version.h"

#ifdef USE_NETWORK
#include "esphome/components/network/util.h"
#endif
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif
#ifdef USE_API
#include "esphome/components/api/api_connection.h"
#include "esphome/components/api/api_server.h"
#endif
#if defined(USE_API) && defined(USE_API_NOISE) && !defined(USE_API_NOISE_PSK_FROM_YAML)
#define RIDEN_WEB_PAIRING  // Home Assistant sets the API's key: the page can close that door
#endif
#ifdef USE_LOGGER
#include "esphome/components/logger/logger.h"
#endif

#ifdef USE_ESP32
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_system.h>
#ifdef USE_WIFI
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <lwip/inet.h>
#endif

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

#include <map>

#include "esphome/core/alloc_helpers.h"
#endif

namespace esphome {
namespace riden_web {

static const char *const TAG = "riden_web";
static const char *const LOGIN_USER = "admin";  // with the own password (require_password)

// ---------------------------------------------------------------------------
// Transport-independent request handling
// ---------------------------------------------------------------------------

static bool match_prefix(const std::string &base, const char *url, size_t len, std::string &sub) {
  if (len < base.size() || base.compare(0, base.size(), url, base.size()) != 0)
    return false;
  sub.assign(url + base.size(), len - base.size());
  return sub.empty() || sub == "/" || sub.compare(0, 5, "/api/") == 0 || sub == "/mcp" || sub == "/mcp/" ||
         sub == "/llms.txt";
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
  info.board = this->board_;
  info.hardware = &this->hardware_;
  if (this->rgb_led_)
    info.led = status_led_name(this->get_status_led());
  info.led_swapped = this->led_swapped_;
  info.http = this->http_on_;
  info.rest_api = this->rest_api_;
  info.mcp = this->mcp_available_ ? &this->mcp_ : nullptr;
#ifdef USE_RIDEN_WEB_HTTPS
  info.https_available = true;
  info.https_running = this->https_.running();
  info.https_fingerprint = this->https_.fingerprint();
  info.https_endorsed = this->https_.endorsed();
#endif
#ifdef ESPHOME_PROJECT_VERSION
  info.project_name = ESPHOME_PROJECT_NAME;
  info.project_version = ESPHOME_PROJECT_VERSION;
#endif
  info.uptime_s = static_cast<uint32_t>(millis_64() / 1000);
  info.boot_id = this->boot_id_;
  info.hotspot_own_password = this->hotspot_own_password();
  info.password_managed = this->require_password_;
  info.password_missing = this->parent_->is_password_missing();
  info.login = this->login_on_ || this->username_ != nullptr;
  char mac[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
  info.mac = get_mac_address_pretty_into_buffer(mac);
#ifdef USE_ESP32
  multi_heap_info_t heap;
  heap_caps_get_info(&heap, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  info.heap_total = heap.total_free_bytes + heap.total_allocated_bytes;
  info.heap_free = heap.total_free_bytes;
  info.heap_min_free = heap.minimum_free_bytes;
  info.heap_largest_block = heap.largest_free_block;
#endif
#ifdef USE_RIDEN_WEB_TEMPERATURE
  // No old value while the sensor doesn't answer.
  if (this->temperature_ != nullptr && this->temperature_->has_state() &&
      !this->temperature_component_->status_has_warning())
    info.temperature = this->temperature_->state;
#endif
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
#ifdef USE_ESP32
    {
      LockGuard guard(this->ip_mutex_);
      info.static_ip = this->static_ip_.on(info.ssid);
      info.ip_trial_s = this->static_ip_.trial_left_s(millis());
    }
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip{};
    if (netif != nullptr && esp_netif_get_ip_info(netif, &ip) == ESP_OK) {
      info.network = {ntohl(ip.ip.addr), ntohl(ip.netmask.addr), ntohl(ip.gw.addr)};
      esp_netif_dns_info_t dns{};
      if (esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK && dns.ip.type == ESP_IPADDR_TYPE_V4)
        info.network.dns1 = ntohl(dns.ip.u_addr.ip4.addr);
      if (esp_netif_get_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns) == ESP_OK && dns.ip.type == ESP_IPADDR_TYPE_V4)
        info.network.dns2 = ntohl(dns.ip.u_addr.ip4.addr);
    }
#endif
  }
#endif
}

// Lower-case host part of a Host header or an Origin's authority, without the port.
static std::string host_only(std::string host) {
  if (!host.empty() && host[0] == '[') {  // [IPv6]:port
    const size_t end = host.find(']');
    host = host.substr(1, end == std::string::npos ? std::string::npos : end - 1);
  } else {
    const size_t colon = host.find(':');
    if (colon != std::string::npos)
      host.resize(colon);
  }
  for (auto &c : host)
    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  if (!host.empty() && host.back() == '.')
    host.pop_back();
  return host;
}

bool RidenWeb::origin_allowed_(const HttpRequest &request) const {
  const std::string origin = request.header("Origin");
  if (origin.empty())
    return true;  // not a browser: curl, scripts, Home Assistant, MCP clients
  const size_t scheme = origin.find("://");
  if (scheme == std::string::npos)
    return false;
  const std::string host = host_only(request.header("Host"));
  if (host.empty() || host_only(origin.substr(scheme + 3)) != host)
    return false;  // cross-site
  // Same-origin, but a DNS rebinding page is "same-origin" too: the browser must have used the
  // dongle's own name or address.
  std::string name = App.get_name().c_str();
  for (auto &c : name)
    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  if (host == name || host == name + ".local" || host == "localhost" || host == "127.0.0.1")
    return true;
#ifdef USE_WIFI
  if (wifi::global_wifi_component != nullptr) {
    for (auto &ip : wifi::global_wifi_component->get_ip_addresses()) {
      char buf[network::IP_ADDRESS_BUFFER_SIZE];
      if (host == host_only(ip.str_to(buf)))
        return true;
    }
    if (wifi::global_wifi_component->is_ap_active() && host == "192.168.4.1")
      return true;
  }
#endif
  return false;
}

void RidenWeb::handle_api_v1_(const HttpRequest &request, HttpResponse &response) {
  std::string route = request.sub.substr(7);  // after "/api/v1"
  if (!route.empty() && route[0] == '/')
    route.erase(0, 1);
  if (!route.empty() && route.back() == '/')
    route.pop_back();
  if (request.method == HttpRequest::OTHER) {
    response.status = 405;
    response.allow = "GET, POST";
    response.body = v1::error_body("use GET or POST");
    return;
  }
  JsonValue json;
  const bool has_json = request.method == HttpRequest::POST && !request.body.empty();
  if (has_json) {
    std::string error;
    if (!json_parse(request.body, json, error)) {
      response.status = 400;
      response.body = v1::error_body("invalid JSON: " + error);
      return;
    }
  }
  auto snap_ptr = std::make_unique<riden::Snapshot>();
  riden::Snapshot &snap = *snap_ptr;
  this->parent_->snapshot(snap);
  DongleInfo info;
  this->dongle_info_(info);
  std::vector<Command> commands;
  {
    LockGuard guard(this->history_mutex_);
    response.status = handle_api_v1(request.method == HttpRequest::POST, route, has_json ? &json : nullptr,
                                    request.params, snap, info, this->mcp_, this->history_view_(), commands,
                                    response.body);
  }
  if (response.status == 405)
    response.allow = route.empty() || route == "status" || route == "info" || route == "presets" || route == "history"
                         ? "GET"
                         : "POST";
  this->queue_(commands);
}

// GET: the authority's certificate, to install it on a phone or computer. POST: the same certificate signed by
// the vendor (tools/dongle_ca.py). Nothing else is accepted, so it needs no more protection than the rest.
void RidenWeb::handle_certificate_(const HttpRequest &request, HttpResponse &response) {
#ifdef USE_RIDEN_WEB_HTTPS
  if (request.method == HttpRequest::OTHER) {
    response.status = 405;
    response.allow = "GET, POST";
    response.body = v1::error_body("use GET or POST");
    return;
  }
  if (request.method == HttpRequest::POST) {
    if (this->https_.endorse(request.body)) {
      ESP_LOGI(TAG, "This dongle's authority has been endorsed");
      response.body = "{\"ok\":true}";
    } else {
      response.status = 400;
      response.body = v1::error_body("not this dongle's certificate, signed by the vendor");
    }
    return;
  }
  response.body = this->https_.authority_pem();
  if (response.body.empty()) {
    response.status = 503;
    response.body = v1::error_body("the certificate is being made, try again in a few seconds");
    return;
  }
  response.content_type = "application/x-x509-ca-cert";
  response.disposition = "attachment; filename=\"" + std::string(App.get_name().c_str()) + ".crt\"";
#else
  response.status = 404;
  response.body = v1::error_body("this firmware has no HTTPS");
#endif
}

void RidenWeb::handle_mcp_(const HttpRequest &request, HttpResponse &response) {
  if (request.method != HttpRequest::POST) {
    // No server-to-client stream (GET) and no sessions (DELETE).
    response.status = 405;
    response.allow = "POST";
    response.body = "{\"ok\":false,\"error\":\"use POST\"}";
    return;
  }
  McpHeaders headers;
  headers.protocol_version = request.header("MCP-Protocol-Version");
  headers.method = request.header("Mcp-Method");
  headers.name = request.header("Mcp-Name");
  auto snap_ptr = std::make_unique<riden::Snapshot>();
  riden::Snapshot &snap = *snap_ptr;
  this->parent_->snapshot(snap);
#ifdef ESPHOME_PROJECT_VERSION
  const char *version = ESPHOME_PROJECT_VERSION;
#else
  const char *version = ESPHOME_VERSION;
#endif
  const McpServerInfo server{"riden-dongle", App.get_name().c_str(), version};
  std::vector<Command> commands;
  McpReply reply;
  {
    LockGuard guard(this->history_mutex_);
    reply = mcp_handle(request.body, headers, snap, this->mcp_, server, this->history_view_(), commands);
  }
  if (!commands.empty())
    ESP_LOGI(TAG, "MCP: %u command(s) queued", unsigned(commands.size()));
  this->queue_(commands);
  response.status = reply.status;
  response.body = std::move(reply.body);
}

// The HTTP server task has a small stack (4.5 KB on ESP32): each kind of request is handled
// in its own function, so their locals never share one frame, and PSU snapshots live on the heap.
void RidenWeb::handle(const HttpRequest &request, HttpResponse &response) {
  const std::string &sub = request.sub;
  // Setup mode (the hotspot runs with the public password, or a new dongle has none yet): only the
  // page, its state (without any PSU data), the WiFi/password settings and a reboot. No factory
  // reset: with the published password anyone in range could erase a dongle whose network is down for a moment.
  if (this->parent_->is_setup_mode() &&
      !(sub.empty() || sub == "/" || sub == "/api/state" || sub == "/api/wifi" || sub == "/api/reboot")) {
    response.status = 403;
    response.body = this->parent_->is_password_missing()
                        ? "{\"ok\":false,\"error\":\"setup mode: choose a password on the dongle's web page first\"}"
                        : "{\"ok\":false,\"error\":\"setup mode: the dongle has no WiFi network and runs its setup "
                          "hotspot, so the PSU can't be used. Join a network, or set an own password.\"}";
    return;
  }
#if defined(USE_ESP32) && defined(USE_WIFI)
  if (this->parent_->is_setup_mode() || wifi::global_wifi_component->is_ap_active()) {
    // It may have come over the hotspot, which says nothing about the fixed address.
  } else {
    LockGuard guard(this->ip_mutex_);
    if (this->static_ip_.reached())
      this->ip_save_ = true;
  }
#endif
  const bool api_v1 = sub == "/api/v1" || sub.compare(0, 8, "/api/v1/") == 0;
  const bool mcp = sub == "/mcp" || sub == "/mcp/";
  if (api_v1 || mcp) {
    // The certificate stays: it is no control of the PSU, and the page offers it.
    const bool certificate = sub == "/api/v1/certificate" || sub == "/api/v1/certificate/";
    if (mcp ? !this->mcp_.enabled : !this->rest_api_ && !certificate) {
      response.status = 404;
      response.body = !mcp                     ? "{\"ok\":false,\"error\":\"the REST API is turned off on the dongle's page\"}"
                      : this->mcp_available_ ? "{\"ok\":false,\"error\":\"MCP is turned off on the dongle's page\"}"
                                             : "{\"ok\":false,\"error\":\"MCP is not enabled on this dongle (riden_web: mcp:)\"}";
      return;
    }
    if (!this->origin_allowed_(request)) {
      response.status = 403;
      response.body = "{\"ok\":false,\"error\":\"origin not allowed\"}";
      return;
    }
    if (request.body_too_large) {
      response.status = 413;
      response.body = "{\"ok\":false,\"error\":\"request body too large\"}";
      return;
    }
    if (mcp) {
      this->handle_mcp_(request, response);
    } else if (certificate) {
      this->handle_certificate_(request, response);
    } else {
      this->handle_api_v1_(request, response);
    }
    return;
  }
  this->handle_page_(request, response);
}

void RidenWeb::handle_page_(const HttpRequest &request, HttpResponse &response) {
  const std::string &sub = request.sub;
  const std::string &prefix = request.prefix;
  const ParamGetter &params = request.params;
  const bool is_post = request.method == HttpRequest::POST;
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
    response.link = "<" + prefix + "/llms.txt>; rel=\"describedby\"";
    return;
  }
  if (sub == "/llms.txt") {
    response.content_type = "text/plain; charset=utf-8";  // Markdown, but browsers show plain text
    response.body = render_llms_txt(this->mcp_, this->rest_api_);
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
    if (snap.setup_mode) {
      // Nothing about the PSU or the firmware: only what the WiFi and hotspot settings need.
      riden::Snapshot blank;
      blank.paused = true;
      blank.setup_mode = true;
      response.body = render_state(blank, info, FirmwareInfo{});
      return;
    }
    response.body = render_state(snap, info, firmware);
    return;
  }
  if (sub == "/api/info") {
    response.body = v1::render_info(snap, info, this->mcp_);
    return;
  }
  if (sub == "/api/history") {
    LockGuard guard(this->history_mutex_);
    HistoryView view = this->history_view_();
    view.samples = &this->history_;  // the page gets an empty list, not an error, when it is off
    response.body = render_history_request(params, view, snap);
    return;
  }

  if (sub == "/api/logs") {
    std::string text;
    uint32_t after = 0;
    if (params("after", text) && !detail::parse_uint(text, after))
      after = 0;
    LockGuard guard(this->log_mutex_);
    response.body = this->logs_.render(after);
    return;
  }
  if (sub == "/api/reboot") {
    if (!is_post) {
      response.status = 405;
      response.body = "{\"ok\":false,\"error\":\"use POST\"}";
      return;
    }
    std::vector<Command> reboot{Command{Command::REBOOT}};
    this->queue_(reboot);
    response.body = "{\"ok\":true}";
    return;
  }
  if (sub == "/api/factory-reset") {
    if (!is_post) {
      response.status = 405;
      response.body = "{\"ok\":false,\"error\":\"use POST\"}";
      return;
    }
    if (firmware.state == FirmwareInfo::INSTALLING) {
      // The dongle restarts at the end of the update, and the reset would be lost.
      response.status = 409;
      response.body = "{\"ok\":false,\"error\":\"an update is being installed\"}";
      return;
    }
    std::vector<Command> reset{Command{Command::FACTORY_RESET}};
    this->queue_(reset);
    response.body = "{\"ok\":true}";
    return;
  }
  if (sub == "/api/ha-pairing") {
    if (!is_post) {
      response.status = 405;
      response.body = "{\"ok\":false,\"error\":\"use POST\"}";
      return;
    }
    if (!firmware.pairing_managed || firmware.ha_paired) {
      response.status = 409;
      response.body = firmware.ha_paired ? "{\"ok\":false,\"error\":\"Home Assistant is already paired\"}"
                                         : "{\"ok\":false,\"error\":\"Home Assistant can pair at any time\"}";
      return;
    }
    std::vector<Command> open{Command{Command::OPEN_PAIRING}};
    this->queue_(open);
    response.body = "{\"ok\":true}";
    return;
  }
#ifdef USE_RIDEN_WEB_UPLOAD
  if (RidenWeb::is_upload(sub)) {
    if (!is_post) {
      response.status = 405;
      response.body = "{\"ok\":false,\"error\":\"use POST\"}";
      return;
    }
    this->handle_upload_(request, response);
    return;
  }
#endif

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
    const bool valid = wifi_request ? parse_wifi(params, info.wifi_available, this->require_password_, commands, error)
                                    : parser(params, snap, commands, error);
    status = valid ? 200 : 400;
  }
  if (status == 200) {
    // Whoever turns HTTP off has to be able to use HTTPS, else the page would be gone for them.
    for (const auto &c : commands) {
      if (c.type == Command::SET_HTTP && !c.flag && !request.secure) {
        status = 409;
        error = "open this page over https:// to turn HTTP off";
      } else if (c.type == Command::SET_IP && c.flag && !info.wifi_connected) {
        status = 409;
        error = "join the WiFi network first";
      } else if (!this->mcp_available_ && c.type >= Command::SET_MCP && c.type <= Command::SET_MCP_CURRENT) {
        status = 409;
        error = "this build has no MCP server";
      }
    }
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

// Stored on the dongle (a factory reset turns HTTP on again).
void RidenWeb::load_http_() {
  this->http_pref_ = global_preferences->make_preference<bool>(fnv1_hash("riden_http_v1"));
  bool on = true;
  if (this->http_pref_.load(&on))
    this->http_on_ = on;
}

// Stored on the dongle (a factory reset brings the YAML's settings back).
struct ServiceSettings {
  uint8_t rest_api;
  uint8_t mcp;
  uint8_t mcp_read_only;
  float mcp_max_voltage;
  float mcp_max_current;
};

void RidenWeb::load_services_() {
  this->services_pref_ = global_preferences->make_preference<ServiceSettings>(fnv1_hash("riden_services_v1"));
  ServiceSettings stored{};
  if (!this->services_pref_.load(&stored))
    return;
  this->rest_api_ = stored.rest_api != 0;
  if (this->mcp_available_)
    this->mcp_ = {stored.mcp != 0, stored.mcp_read_only != 0, stored.mcp_max_voltage, stored.mcp_max_current};
}

void RidenWeb::save_services_() {
  ServiceSettings stored{};
  stored.rest_api = this->rest_api_;
  stored.mcp = this->mcp_.enabled;
  stored.mcp_read_only = this->mcp_.read_only;
  stored.mcp_max_voltage = this->mcp_.max_voltage;
  stored.mcp_max_current = this->mcp_.max_current;
  this->services_pref_.save(&stored);
  global_preferences->sync();
  ESP_LOGI(TAG, "REST API: %s, MCP: %s%s, at most %.2f V, %.2f A (0: no limit)", ONOFF(this->rest_api_),
           ONOFF(this->mcp_.enabled), this->mcp_.read_only ? " (read only)" : "", this->mcp_.max_voltage,
           this->mcp_.max_current);
}

#ifdef USE_WIFI
// ESPHome keeps a working connection, whatever has been changed: leave it, once the reply has gone out.
void RidenWeb::reconnect_wifi_() {
  this->set_timeout(500, [this]() {
    auto *wifi = wifi::global_wifi_component;
    wifi->disable();
    // enable() loads the stored network, and picks where that is stored by whether it knows one already. Make it
    // the same place as at the start, or later changes would be stored where no start looks for them.
    if (!this->wifi_from_yaml_)
      wifi->clear_sta();
    wifi->enable();
  });
}
#endif

#if defined(USE_ESP32) && defined(USE_WIFI)
void RidenWeb::load_ip_() {
  this->ip_pref_ = global_preferences->make_preference<StoredIp>(fnv1_hash("riden_static_ip_v1"), true);
  StoredIp stored{};
  if (this->ip_pref_.load(&stored))
    this->static_ip_.load(stored);
}

// ESPHome's own fixed addresses are part of the firmware. This runs after ESP-IDF's handler for the same event,
// which has just started DHCP.
void RidenWeb::on_wifi_joined_(void *arg, const char *base, int32_t id, void *data) {
  auto *self = static_cast<RidenWeb *>(arg);
  const auto *event = static_cast<wifi_event_sta_connected_t *>(data);
  const std::string ssid(reinterpret_cast<const char *>(event->ssid), event->ssid_len);
  IpSettings s;
  {
    LockGuard guard(self->ip_mutex_);
    const IpSettings *wanted = self->static_ip_.joined(ssid);
    if (wanted == nullptr)
      return;
    s = *wanted;
  }
  esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (netif == nullptr)
    return;
  esp_err_t err = esp_netif_dhcpc_stop(netif);
  if (err == ESP_OK || err == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
    esp_netif_ip_info_t ip{};
    ip.ip.addr = htonl(s.ip);
    ip.netmask.addr = htonl(s.netmask);
    ip.gw.addr = htonl(s.gateway);
    err = esp_netif_set_ip_info(netif, &ip);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Fixed IP address not set: %s", esp_err_to_name(err));
    esp_netif_dhcpc_start(netif);
    return;
  }
  // After the address, which clears them.
  esp_netif_dns_info_t dns{};
  dns.ip.type = ESP_IPADDR_TYPE_V4;
  dns.ip.u_addr.ip4.addr = htonl(s.dns1 != 0 ? s.dns1 : s.gateway);
  esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns);
  if (s.dns2 != 0) {
    dns.ip.u_addr.ip4.addr = htonl(s.dns2);
    esp_netif_set_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns);
  }
  ESP_LOGI(TAG, "Fixed IP address %s", format_ipv4(s.ip).c_str());
}

void RidenWeb::update_ip_(uint32_t now) {
  if (!this->ip_events_) {  // WiFi, and with it ESP-IDF's own handler, is set up after us
    this->ip_events_ = true;
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, &RidenWeb::on_wifi_joined_, this);
  }
  bool save, expired;
  StoredIp stored;
  {
    LockGuard guard(this->ip_mutex_);
    save = this->ip_save_;
    this->ip_save_ = false;
    expired = this->static_ip_.expired(now);
    stored = this->static_ip_.stored();
  }
  if (save) {
    ESP_LOGI(TAG, "Reached at the new fixed IP address: it stays");
    this->ip_pref_.save(&stored);
    global_preferences->sync();
  }
  if (expired) {
    ESP_LOGW(TAG, "Nobody opened the page at the new fixed IP address: back to the settings before");
    this->reconnect_wifi_();
  }
}
#endif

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
        this->check_for_update_(this->schedule_.button());
      }
#endif
      break;
    case Command::SET_AUTO_CHECK:
#ifdef USE_UPDATE
      ESP_LOGI(TAG, "Looking for new releases: %s", command.flag ? "automatically" : "only when asked");
      this->schedule_.set_automatic(command.flag);
      this->auto_check_pref_.save(&command.flag);
      global_preferences->sync();
      this->set_check_source_(CheckReason::BUTTON, !command.flag, false);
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
    case Command::SET_LED_SWAP:
      ESP_LOGI(TAG, "Status LED: red and green %s", command.flag ? "swapped" : "not swapped");
      this->led_swapped_ = command.flag;
      this->led_pref_.save(&command.flag);
      global_preferences->sync();
      break;
    case Command::SET_HTTP:
      ESP_LOGI(TAG, "HTTP: %s", command.flag ? "on" : "off (HTTPS only; the hotspot keeps HTTP)");
      this->http_on_ = command.flag;
      this->http_pref_.save(&command.flag);
      global_preferences->sync();
      break;
    case Command::SET_WIFI:
#ifdef USE_WIFI
      ESP_LOGI(TAG, "Saving WiFi network '%s' and reconnecting", command.ssid.c_str());
      wifi::global_wifi_component->save_wifi_sta(command.ssid, command.password);
      // Not without a network: the page is open over the hotspot then, and WiFi tries the new one anyway.
      if (wifi::global_wifi_component->is_connected())
        this->reconnect_wifi_();
#endif
      break;
    case Command::SET_IP:
#if defined(USE_ESP32) && defined(USE_WIFI)
    {
      auto *wifi = wifi::global_wifi_component;
      char ssid[wifi::SSID_BUFFER_SIZE];
      if (command.flag && !wifi->is_connected())
        break;
      StoredIp stored;
      {
        LockGuard guard(this->ip_mutex_);
        if (command.flag) {
          this->static_ip_.start_trial(command.ip, wifi->wifi_ssid_to(ssid), millis());
        } else {
          this->static_ip_.use_dhcp();
        }
        stored = this->static_ip_.stored();
      }
      if (command.flag) {
        ESP_LOGI(TAG, "Trying the fixed IP address %s for %" PRIu32 " s", format_ipv4(command.ip.ip).c_str(),
                 IP_TRIAL_MS / 1000);
      } else {
        ESP_LOGI(TAG, "IP address from the network (DHCP)");
        this->ip_pref_.save(&stored);
        global_preferences->sync();
      }
      if (wifi->is_connected())
        this->reconnect_wifi_();
    }
#endif
      break;
    case Command::SET_REST_API:
      this->rest_api_ = command.flag;
      this->save_services_();
      break;
    case Command::SET_MCP:
      this->mcp_.enabled = command.flag;
      this->save_services_();
      break;
    case Command::SET_MCP_READ_ONLY:
      this->mcp_.read_only = command.flag;
      this->save_services_();
      break;
    case Command::SET_MCP_VOLTAGE:
      this->mcp_.max_voltage = command.limit;
      this->save_services_();
      break;
    case Command::SET_MCP_CURRENT:
      this->mcp_.max_current = command.limit;
      this->save_services_();
      break;
    case Command::REBOOT:
      // After the reply has gone out. The PSU keeps its output as it is.
      ESP_LOGI(TAG, "Reboot requested from the web page");
      this->set_timeout(500, []() { App.safe_reboot(); });
      break;
    case Command::FACTORY_RESET:
      ESP_LOGW(TAG, "Factory reset requested from the web page: erasing all settings");
      this->set_timeout(500, []() {
        // Nothing can be saved between the two: on the ESP32 storage stays closed until the restart.
        global_preferences->reset();
        global_preferences->sync();  // only the host build needs it, to write its emptied file
        App.safe_reboot();
      });
      break;
    case Command::SET_AP_PASSWORD:
      this->save_hotspot_(command.password);
#if defined(USE_WIFI) && defined(USE_WIFI_AP)
      // The hotspot is configured before WiFi starts: restart once the reply has gone out.
      ESP_LOGI(TAG, "Password changed: restarting");
      this->set_timeout(1000, []() { App.safe_reboot(); });
#endif
      break;
    case Command::OPEN_PAIRING:
      this->pairing_open_ = true;
      this->pairing_opened_ms_ = millis();
      this->update_pairing_();
      ESP_LOGI(TAG, "Home Assistant may pair for the next %" PRIu32 " s", this->pairing_window_s_);
      break;
  }
}

#ifdef USE_UPDATE
#ifdef ESPHOME_PROJECT_VERSION
static const char *const RUNNING_VERSION = ESPHOME_PROJECT_VERSION;
#else
static const char *const RUNNING_VERSION = ESPHOME_VERSION;
#endif

namespace {
// The update entity only learns the versions with its first successful check, and only it can set them.
struct UpdateAccess : public update::UpdateEntity {
  static update::UpdateInfo &info(update::UpdateEntity *entity) { return entity->*(&UpdateAccess::update_info_); }
};
}  // namespace

// Until a check succeeds, Home Assistant would show an update entity without any version. The latest version is set as
// well: Home Assistant would take an empty one for a new release.
void RidenWeb::publish_installed_version_() {
  if (this->update_ == nullptr || !this->update_->update_info.current_version.empty())
    return;
  auto &info = UpdateAccess::info(this->update_);
  info.current_version = RUNNING_VERSION;
  info.latest_version = info.current_version;
  this->update_->publish_state();
}

void RidenWeb::init_update_() {
  if (this->update_ == nullptr)
    return;
  this->auto_check_pref_ = global_preferences->make_preference<bool>(fnv1_hash("riden_auto_check_v1"));
  bool automatic = true;
  if (this->auto_check_pref_.load(&automatic))
    this->schedule_.set_automatic(automatic);
  this->install_pref_ = global_preferences->make_preference<StoredInstall>(fnv1_hash("riden_install_v1"));
  if (this->install_pref_.load(&this->install_)) {
    this->install_.target[sizeof(this->install_.target) - 1] = '\0';
    this->install_result_ = install_result(this->install_, RUNNING_VERSION);
  }
  if (this->update_source_ == nullptr)
    return;  // another kind of update entity: it looks by itself, wherever it wants
  // From here on the entity only looks when told to (its own timer hasn't started yet: it is set up after us).
  const uint32_t interval = this->take_update_interval_(this->update_component_);
  this->schedule_.configure(interval == SCHEDULER_DONT_RUN ? 0 : interval);
#ifdef USE_HOST
  // "<ms per minute>,<ms between regular checks>": the tests can't wait for hours.
  if (const char *timing = getenv("RIDEN_TEST_CHECKS"); timing != nullptr) {
    unsigned minute = 0, regular = 0;
    if (sscanf(timing, "%u,%u", &minute, &regular) == 2)
      this->schedule_.configure(regular, minute);
  }
#endif
  this->github_manifest_ = this->update_source_(this->update_component_);
  this->update_->add_on_state_callback([this]() { this->on_update_state_(); });
  this->set_check_source_(CheckReason::BUTTON, !this->schedule_.is_automatic(), false);
}

namespace {
#ifdef USE_ESP32
const char *reset_cause() {
  switch (esp_reset_reason()) {
    case ESP_RST_PANIC:
    case ESP_RST_CPU_LOCKUP:
      return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
      return "watchdog";
    case ESP_RST_BROWNOUT:
    case ESP_RST_PWR_GLITCH:
      return "power";
    default:  // also ESP_RST_WDT: a plain restart may show up as that
      return "normal";
  }
}
#else
const char *reset_cause() { return "normal"; }
#endif
}  // namespace

// `once`: with what is only told once (see UpdateReport).
void RidenWeb::set_check_source_(CheckReason reason, bool direct, bool once) {
  if (this->set_update_source_ == nullptr)
    return;
  if (direct || this->update_server_.empty()) {
    this->set_update_source_(this->update_component_, this->github_manifest_.c_str());
    return;
  }
  UpdateReport report;
  report.from = RUNNING_VERSION;
  report.board = this->update_board_;
  report.model = this->parent_->last_model().name;
  report.psu_version = "unknown";
  if (const unsigned fw = this->parent_->last_firmware(); fw != 0) {
    char buf[12];
    snprintf(buf, sizeof(buf), "%u.%02u", fw / 100, fw % 100);
    report.psu_version = buf;
  }
#ifdef USE_WIFI
  if (wifi::global_wifi_component != nullptr && wifi::global_wifi_component->is_connected())
    report.signal = signal_level(wifi::global_wifi_component->wifi_rssi());
#endif
#ifdef USE_ESP32
  report.memory = memory_level(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
#endif
  if (this->firmware_.encryption)
    report.ha = this->firmware_.ha_paired ? "yes" : "no";
  if (once) {
    if (!this->reset_reported_)
      report.reset = reset_cause();
    report.result = this->install_result_;
  }
  this->set_update_source_(this->update_component_,
                           update_check_url(this->update_server_, report, reason).c_str());
}

void RidenWeb::check_for_update_(const UpdateCheck &check) {
  this->set_check_source_(check.reason, check.direct, true);
  this->update_->check();
  // The running check keeps its address. This one is for a check that Home Assistant asks for.
  this->set_check_source_(CheckReason::BUTTON, !this->schedule_.is_automatic(), false);
}

// The update entity has news: here, whether a check has reached the update server.
void RidenWeb::on_update_state_() {
  const auto state = this->update_->state;
  if ((state != update::UPDATE_STATE_NO_UPDATE && state != update::UPDATE_STATE_AVAILABLE) ||
      this->update_component_->status_has_error() ||
      !on_update_server(this->update_server_, this->update_->update_info.firmware_url))
    return;
  this->reset_reported_ = true;
  if (this->install_result_[0] != '\0') {
    this->install_result_ = "";
    this->save_install_(StoredInstall::NONE);
  }
}

void RidenWeb::save_install_(uint8_t state) {
  this->install_ = StoredInstall{};
  this->install_.state = state;
  if (state == StoredInstall::STARTED)
    strncpy(this->install_.target, this->update_->update_info.latest_version.c_str(), sizeof(this->install_.target) - 1);
  this->install_pref_.save(&this->install_);
  global_preferences->sync();
}

optional<bool> RidenWeb::update_check_failed() const {
  // Whoever has turned the automatic checks off doesn't miss them.
  if (this->firmware_.check_failed)
    return this->firmware_.automatic;
  if (this->firmware_.state == FirmwareInfo::UNKNOWN)
    return {};
  return false;
}
#endif

// Copies what the web UI shows about firmware updates and HA pairing, for the HTTP task.
void RidenWeb::refresh_firmware_() {
  FirmwareInfo fw;
#ifdef ESPHOME_PROJECT_VERSION
  fw.current = ESPHOME_PROJECT_VERSION;
#else
  fw.current = ESPHOME_VERSION;
#endif
#ifdef USE_RIDEN_WEB_UPLOAD
  fw.upload = true;
#endif
#ifdef USE_UPDATE
  if (this->update_ != nullptr) {
    const auto &u = this->update_->update_info;
    fw.updates = true;
    fw.automatic = this->schedule_.is_automatic();
    fw.state = static_cast<uint8_t>(this->update_->state);
    fw.has_progress = u.has_progress;
    fw.progress = u.progress;
    if (fw.state != FirmwareInfo::UNKNOWN)  // before that it is only a stand-in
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
    fw.ha_paired = api::global_api_server->get_noise_ctx().has_psk() && !this->pairing_blocked_();
#ifdef RIDEN_WEB_PAIRING
    fw.pairing_managed = this->login_on_;
    fw.pairing_left_s = this->pairing_left_s_();
#endif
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
#ifdef USE_UPDATE
  // Installations by the update entity (not a file, or ESPHome): how did it go?
  if (state == ota::OTA_STARTED && this->update_ != nullptr &&
      this->update_->state == update::UPDATE_STATE_INSTALLING) {
    this->install_started_ = true;
    this->save_install_(StoredInstall::STARTED);
  }
  if (this->install_started_ && (state == ota::OTA_ABORT || state == ota::OTA_ERROR)) {
    this->install_started_ = false;
    this->save_install_(StoredInstall::FAILED);
    this->install_result_ = "failed";
    this->ask_github_ = on_update_server(this->update_server_, this->update_->update_info.firmware_url);
  }
#endif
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

#ifdef USE_RIDEN_WEB_UPLOAD
void RidenWeb::upload_data(const void *connection, uint8_t *data, size_t len, size_t index, size_t total) {
  LockGuard guard(this->upload_mutex_);
  if (index == 0) {
    if (this->parent_->is_setup_mode())
      return;  // handle() refuses the request
    if (this->upload_connection_ != connection && this->upload_.is_active())
      return;  // handle_upload_() refuses it
    this->upload_connection_ = connection;
    this->upload_.start(total);
  }
  if (this->upload_connection_ == connection)
    this->upload_.write(data, len);
}

void RidenWeb::upload_abandon(const void *connection) {
  LockGuard guard(this->upload_mutex_);
  if (this->upload_connection_ == connection)
    this->upload_.abandon();
}

void RidenWeb::init_upload_() {
  this->upload_.set_state_callback([this](ota::OTAState state, float progress, uint8_t error) {
#ifdef USE_OTA_STATE_LISTENER
    // Tell everyone, as for any other update: this page shows it, and the PSU component keeps the
    // remote control mode over the restart. Listeners expect the main loop.
    this->defer([state, progress, error]() {
      ota::get_global_ota_callback()->notify_ota_state(state, progress, error, nullptr);
    });
#endif
  });
}

void RidenWeb::handle_upload_(const HttpRequest &request, HttpResponse &response) {
  std::string error;
  {
    LockGuard guard(this->upload_mutex_);
    if (this->upload_connection_ == request.connection) {
      response.status = this->upload_.finish(error);
    } else {
      response.status = 409;
      error = "no file received, or another upload is running";
    }
  }
  if (response.status == 200) {
    response.body = "{\"ok\":true}";
    // After the reply has gone out. The PSU keeps its output as it is.
    this->set_timeout(500, []() { App.safe_reboot(); });
    return;
  }
  JsonWriter j;
  j.begin_object();
  j.key("ok");
  j.boolean(false);
  j.key("error");
  j.string(error.c_str());
  j.end_object();
  response.body = j.str();
}
#endif

StatusLed RidenWeb::get_status_led() const {
  bool connected = true, hotspot = false;
#ifdef USE_WIFI
  if (wifi::global_wifi_component != nullptr) {
    connected = wifi::global_wifi_component->is_connected();
    hotspot = wifi::global_wifi_component->is_ap_active();
  }
#endif
  return status_led(connected, hotspot, this->hotspot_own_password(), this->parent_->is_remote_control(),
                    this->parent_->is_online(), this->parent_->is_not_responding());
}

void RidenWeb::load_led_() {
  this->led_pref_ = global_preferences->make_preference<bool>(fnv1_hash("riden_led_swap_v1"));
  bool swapped;
  if (this->led_pref_.load(&swapped))
    this->led_swapped_ = swapped;
}

void RidenWeb::init_temperature_() {
#ifdef USE_RIDEN_WEB_TEMPERATURE
  // Sensors are set up before us, and Home Assistant can't have connected yet.
  if (this->temperature_component_ == nullptr || !this->temperature_component_->is_failed())
    return;
  ESP_LOGI(TAG, "No temperature sensor on this board");
  this->temperature_->set_internal(true);
  this->temperature_ = nullptr;
#endif
}

void RidenWeb::init_hardware_() {
  read_hardware_info(this->hardware_);
#ifdef USE_TEXT_SENSOR
  auto publish = [](text_sensor::TextSensor *sensor, const std::string &text) {
    if (sensor != nullptr && !text.empty())
      sensor->publish_state(text);
  };
  publish(this->board_text_sensor_, this->board_);
  publish(this->chip_text_sensor_, chip_summary(this->hardware_));
  publish(this->flash_text_sensor_, flash_summary(this->hardware_));
#endif
}

void RidenWeb::init_history_() {
  if (this->history_interval_ms_ == 0 || this->history_samples_ == 0)
    return;
  LockGuard guard(this->history_mutex_);
  this->history_.init(this->history_samples_);
  this->aggregates_.init(this->aggregate_interval_ms_ != 0 ? this->aggregate_samples_ : 0);
  this->last_sample_ms_ = this->last_aggregate_ms_ = millis();
}

HistoryView RidenWeb::history_view_() const {
  HistoryView view;
  view.samples = this->history_.capacity() != 0 ? &this->history_ : nullptr;
  view.step_ms = this->history_interval_ms_;
  view.aggregates = &this->aggregates_;
  view.aggregate_step_ms = this->aggregate_interval_ms_;
  view.now_ms = millis();
  return view;
}

// Once a second, add the current readings to the buckets; once per history interval (and
// aggregate interval), store that bucket as one sample. Nothing is recorded while the PSU is offline or the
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
      const uint16_t v = psu->get_register(riden::reg::V_OUT), i = psu->get_register(riden::reg::I_OUT);
      const uint32_t p =
          riden::combine32(psu->get_register(riden::reg::P_OUT_HI), psu->get_register(riden::reg::P_OUT_LO));
      const uint16_t vin = psu->get_register(riden::reg::V_IN);
      this->bucket_.add(v, i, p, vin);
      if (this->aggregates_.capacity() != 0)
        this->aggregate_bucket_.add(v, i, p, vin);
    }
    if (this->history_.oldest_expired(now) || this->aggregates_.oldest_expired(now)) {
      LockGuard guard(this->history_mutex_);
      while (this->history_.oldest_expired(now))
        this->history_.pop_oldest();
      while (this->aggregates_.oldest_expired(now))
        this->aggregates_.pop_oldest();
    }
  }
  // Takes a bucket whose interval is over; false if it isn't, or nothing was read in it.
  AggregateSample sample;
  auto due = [&](HistoryBucket &bucket, uint32_t &last_ms, uint32_t interval_ms) {
    if (now - last_ms < interval_ms)
      return false;
    last_ms = now;
    if (bucket.empty())
      return false;
    sample = bucket.take(
        now, riden::combine32(psu->get_register(riden::reg::AH_HI), psu->get_register(riden::reg::AH_LO)),
        riden::combine32(psu->get_register(riden::reg::WH_HI), psu->get_register(riden::reg::WH_LO)),
        history_temperature(psu->get_register(riden::reg::TEMP_INT_SIGN), psu->get_register(riden::reg::TEMP_INT_VALUE)),
        psu->has_register(riden::reg::TEMP_EXT_VALUE)
            ? history_temperature(psu->get_register(riden::reg::TEMP_EXT_SIGN),
                                  psu->get_register(riden::reg::TEMP_EXT_VALUE))
            : HISTORY_NO_TEMP);
    return true;
  };
  if (due(this->bucket_, this->last_sample_ms_, this->history_interval_ms_)) {
    LockGuard guard(this->history_mutex_);
    this->history_.push(sample);
  }
  if (this->aggregates_.capacity() != 0 &&
      due(this->aggregate_bucket_, this->last_aggregate_ms_, this->aggregate_interval_ms_)) {
    LockGuard guard(this->history_mutex_);
    this->aggregates_.push(sample);
  }
}

void RidenWeb::loop() {
#ifdef USE_HOST
  this->host_server_poll_();
#endif
  this->update_pairing_();
  this->record_history_();
  const uint32_t now = millis();
#ifdef USE_RIDEN_WEB_HTTPS
  this->https_.loop(now, network::is_connected());
#endif
#ifdef USE_ESP32
  this->update_http_(now);
#endif
#if defined(USE_ESP32) && defined(USE_WIFI)
  this->update_ip_(now);
#endif
  if (this->last_firmware_refresh_ == 0 || now - this->last_firmware_refresh_ >= 1000) {
    this->last_firmware_refresh_ = now != 0 ? now : 1;
#ifdef USE_UPDATE
    this->publish_installed_version_();
#endif
    this->refresh_firmware_();
#ifdef USE_UPDATE
    if (this->update_ != nullptr && !this->ota_active_ && this->firmware_.state != FirmwareInfo::INSTALLING) {
      UpdateCheck check{};
      if (this->ask_github_) {
        ESP_LOGI(TAG, "Installing from the update server failed: asking GitHub");
        this->ask_github_ = false;
        this->check_for_update_({CheckReason::RETRY, true});
      } else if (this->schedule_.poll(network::is_connected(), this->firmware_.check_failed, now, check)) {
        ESP_LOGI(TAG, "Looking for a new release (%s)", check_reason_name(check.reason));
        this->check_for_update_(check);
      }
    }
#endif
  }
#ifdef USE_RIDEN_WEB_UPLOAD
  this->upload_.abandon_if_stale(now);
#endif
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

// Stored on the dongle (erased by a factory reset).
struct HotspotSettings {
  char password[64];  // "" = the public setup password
};

void RidenWeb::on_log_(uint8_t level, const char *message, size_t len) {
  LockGuard guard(this->log_mutex_);
  this->logs_.push(level, message, len, this->log_secret_);
}

// Stored on the dongle (erased by a factory reset). The password itself is in HotspotSettings.
struct AccessSettings {
  uint8_t login;         // the own password is the login
  uint8_t in_use;        // had WiFi or an own password before this firmware: not locked without a login
  uint8_t open_pairing;  // let Home Assistant pair after the next start
};

// Whether someone uses this dongle already, asked once, at the first start with this firmware.
bool RidenWeb::dongle_in_use_() const {
  if (this->hotspot_own_password())
    return true;
#ifdef USE_WIFI
  // WiFi hasn't loaded its network yet: look at what it stored (same key as WiFiComponent::start()).
  auto *wifi = wifi::global_wifi_component;
  if (wifi != nullptr && wifi->has_sta())
    return true;
  wifi::SavedWifiSettings saved{};
  if (global_preferences->make_preference<wifi::SavedWifiSettings>(88491487UL, true).load(&saved) && saved.ssid[0] != 0)
    return true;
#endif
#ifdef USE_HOST
  if (getenv("RIDEN_TEST_IN_USE") != nullptr)
    return true;
#endif
  return false;
}

void RidenWeb::load_access_() {
  if (!this->require_password_)
    return;
#ifdef USE_HOST
  if (const char *window = getenv("RIDEN_TEST_PAIRING_S"))
    this->pairing_window_s_ = strtoul(window, nullptr, 10);
#endif
  random_bytes(this->block_key_, sizeof(this->block_key_));
  this->access_pref_ = global_preferences->make_preference<AccessSettings>(fnv1_hash("riden_access_v1"), true);
  AccessSettings access{};
  if (!this->access_pref_.load(&access)) {
    // Kept from now on: a new dongle that gets its WiFi next must not pass for an old one.
    access.in_use = this->dongle_in_use_();
    this->access_pref_.save(&access);
    global_preferences->sync();
  }
  this->login_on_ = access.login != 0 && this->hotspot_own_password();
  if (this->login_on_ && access.open_pairing != 0) {
    this->pairing_open_ = true;
    this->pairing_opened_ms_ = millis();
    this->save_access_(true, false);
  }
  const bool missing = !this->login_on_ && access.in_use == 0;
  if (missing)
    this->parent_->set_password_missing(true);
  ESP_LOGI(TAG, "Login: %s", this->login_on_ ? "on" : missing ? "no password yet, the PSU is locked" : "off, no password set");
}

void RidenWeb::save_access_(bool login, bool open_pairing) {
  AccessSettings access{};
  this->access_pref_.load(&access);
  access.login = login;
  access.open_pairing = open_pairing;
  this->access_pref_.save(&access);
  global_preferences->sync();
}

bool RidenWeb::pairing_blocked_() const {
#ifdef RIDEN_WEB_PAIRING
  if (!this->require_password_)
    return false;
  noise::psk_t key;
  api::global_api_server->get_noise_ctx().load_psk(key);
  return memcmp(key.data(), this->block_key_, key.size()) == 0;
#else
  return false;
#endif
}

uint32_t RidenWeb::pairing_left_s_() const {
  if (!this->pairing_open_)
    return 0;
  const uint32_t passed = (millis() - this->pairing_opened_ms_) / 1000;
  return passed < this->pairing_window_s_ ? this->pairing_window_s_ - passed : 0;
}

// Without a key the API lets in anyone on the network, who could then use the PSU past the login, or
// set a key. While Home Assistant may not pair, it gets a random key nobody knows, so every
// connection fails. Runs before the API's own loop, so nobody slips in after a start.
void RidenWeb::update_pairing_() {
#ifdef RIDEN_WEB_PAIRING
  if (!this->require_password_ || api::global_api_server == nullptr)
    return;
  auto &ctx = api::global_api_server->get_noise_ctx();
  const bool blocked = this->pairing_blocked_();
  if (ctx.has_psk() && !blocked) {  // paired
    this->pairing_open_ = false;
    return;
  }
  if (this->pairing_open_ && this->pairing_left_s_() == 0) {
    ESP_LOGI(TAG, "Home Assistant pairing closed");
    this->pairing_open_ = false;
  }
  const bool block = (this->login_on_ || this->parent_->is_password_missing()) && !this->pairing_open_;
  if (block == blocked)
    return;
  if (block)
    random_bytes(this->block_key_, sizeof(this->block_key_));
  ctx.set_psk(block ? this->block_key_ : nullptr);
  if (block) {
    for (auto &client : api::global_api_server->active_clients())
      client->on_fatal_error();  // connected without a key
  }
#endif
}

void RidenWeb::load_hotspot_() {
  this->hotspot_pref_ = global_preferences->make_preference<HotspotSettings>(fnv1_hash("riden_hotspot_v1"));
  HotspotSettings stored{};
  if (this->hotspot_pref_.load(&stored)) {
    stored.password[sizeof(stored.password) - 1] = '\0';
    if (!riden::hotspot_password_public(stored.password, strlen(stored.password)))
      memcpy(this->hotspot_password_, stored.password, sizeof(stored.password));
  }
#if defined(USE_WIFI) && defined(USE_WIFI_AP)
  // Runs before WiFi starts (and after the on_boot automation that names the hotspot).
  auto *wifi = wifi::global_wifi_component;
  if (wifi == nullptr || !wifi->has_ap())
    return;
  wifi::WiFiAP ap = wifi->get_ap();
  if (this->hotspot_own_password()) {
    ap.set_password(this->hotspot_password_);
    // "Riden PSU Setup a1b2c3" -> the dongle's name, "riden-a1b2c3": not the setup hotspot any more.
    // A name chosen in the YAML stays.
    const std::string ssid(ap.get_ssid().c_str(), ap.get_ssid().size());
    if (ssid.find(" Setup ") != std::string::npos)
      ap.set_ssid(std::string(App.get_name().c_str()));
    wifi->set_ap(ap);
    ESP_LOGI(TAG, "Hotspot '%s': own password (PSU access over the hotspot allowed)", ap.get_ssid().c_str());
  } else {
    ESP_LOGI(TAG, "Hotspot: public setup password %s (no PSU access while it is up)", riden::SETUP_HOTSPOT_PASSWORD);
  }
  // ESPHome logs it when the hotspot opens. Set before the log listener, so without the lock.
  const std::string password(ap.get_password().c_str(), ap.get_password().size());
  if (!riden::hotspot_password_public(password.c_str(), password.size()))
    this->log_secret_ = password;
#endif
}

void RidenWeb::save_hotspot_(const std::string &password) {
  HotspotSettings stored{};
  strncpy(stored.password, password.c_str(), sizeof(stored.password) - 1);
  this->hotspot_pref_.save(&stored);
  global_preferences->sync();
  if (this->require_password_ && !password.empty()) {
    this->save_access_(true, true);
#ifdef USE_HOST  // no restart: the login starts at once
    this->login_on_ = true;
    this->pairing_open_ = true;
    this->pairing_opened_ms_ = millis();
    this->parent_->set_password_missing(false);
#endif
  }
#ifdef USE_ESP32
  // The web server reads the login from hotspot_password_: it changes with the restart.
  if (this->login_on_)
    return;
#endif
  memcpy(this->hotspot_password_, stored.password, sizeof(stored.password));
  ESP_LOGI(TAG, "Own password %s", password.empty() ? "removed: back to the public setup password" : "set");
}

void RidenWeb::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Riden web UI:\n"
                "  Board: %s\n"
                "  Chip: %s, flash: %s\n"
                "  Path: %s/ (also %s/)\n"
                "  Authentication: %s\n"
                "  History (RAM): %u samples, every %" PRIu32 " ms\n"
                "  Aggregates (RAM): %u samples, every %" PRIu32 " ms",
                this->board_[0] != 0 ? this->board_ : "not set",
                chip_summary(this->hardware_).c_str(), flash_summary(this->hardware_).c_str(), this->base_path_.c_str(), ALIAS_PATH, this->username_ != nullptr || this->login_on_ ? "yes" : "no",
                unsigned(this->history_.capacity()), this->history_interval_ms_,
                unsigned(this->aggregates_.capacity()), this->aggregate_interval_ms_);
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

// Requests are handled on a task of our own: the HTTP server's task has a 4.5 KB stack, too
// small for the API and MCP paths (JSON parsing, number formatting). The server task waits;
// it handles one request at a time, so one job slot is enough.
static const uint32_t WORKER_STACK_SIZE = 8192;

struct WorkerJob {
  const HttpRequest *request;
  HttpResponse *response;
  TaskHandle_t caller;
};

void RidenWeb::worker_task_(void *arg) {
  auto *self = static_cast<RidenWeb *>(arg);
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    auto *job = static_cast<WorkerJob *>(self->worker_job_);
    if (job == nullptr)
      continue;
    self->handle(*job->request, *job->response);
    self->worker_job_ = nullptr;
    xTaskNotifyGive(job->caller);
  }
}

void RidenWeb::handle_on_worker(const HttpRequest &request, HttpResponse &response) {
  if (this->worker_ == nullptr) {
    this->handle(request, response);
    return;
  }
  LockGuard guard(this->worker_mutex_);
  WorkerJob job{&request, &response, xTaskGetCurrentTaskHandle()};
  this->worker_job_ = &job;
  xTaskNotifyGive(static_cast<TaskHandle_t>(this->worker_));
  // The job points into this stack frame: wait until it is done, however long it takes.
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
}

class RidenWebHandler : public AsyncWebHandler {
 public:
  RidenWebHandler(RidenWeb *web, bool secure) : web_(web), secure_(secure) {}

  bool canHandle(AsyncWebServerRequest *request) const override {
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    StringRef url = request->url_to(url_buf);
    std::string sub, prefix;
    if (!this->web_->match(url.c_str(), url.size(), sub, prefix))
      return false;
#ifdef USE_CAPTIVE_PORTAL
    // While the fallback AP is up, the WiFi setup portal owns the root (it must answer
    // every URL to trigger the phone's sign-in popup); the UI stays at /psu/.
    // With an own hotspot password the hotspot is for using the PSU: the page takes the root too,
    // so a phone's sign-in popup opens it.
    if (prefix.empty() && captive_portal::global_captive_portal != nullptr &&
        captive_portal::global_captive_portal->is_active() && !this->web_->hotspot_own_password())
      return false;
#endif
    return true;
  }

  // Non-form bodies (JSON for the API and MCP) arrive in chunks before handleRequest().
  // The server runs one request at a time, so one buffer is enough.
  void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) override {
#ifdef USE_RIDEN_WEB_UPLOAD
    if (index == 0) {
      char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
      StringRef url = request->url_to(url_buf);
      std::string sub, prefix;
      this->upload_ = this->web_->match(url.c_str(), url.size(), sub, prefix) && RidenWeb::is_upload(sub);
    }
    if (this->upload_) {
      this->web_->upload_data(this, data, len, index, total);
      return;
    }
#endif
    if (index == 0) {
      this->body_.clear();
      this->body_too_large_ = total > MAX_BODY_SIZE;
      if (!this->body_too_large_)
        this->body_.reserve(total);
    }
    if (!this->body_too_large_)
      this->body_.append(reinterpret_cast<const char *>(data), len);
  }

  // Origin and login checks are done by web_server_base's guard (see setup()).
  void handleRequest(AsyncWebServerRequest *request) override {
    char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
    StringRef url = request->url_to(url_buf);
    HttpRequest req;
    req.secure = this->secure_;
    req.connection = this;
    this->web_->match(url.c_str(), url.size(), req.sub, req.prefix);
#ifdef USE_RIDEN_WEB_UPLOAD
    if (!RidenWeb::is_upload(req.sub))
      this->web_->upload_abandon(this);
#endif
    req.method = request->method() == HTTP_POST ? HttpRequest::POST
                 : request->method() == HTTP_GET ? HttpRequest::GET
                                                 : HttpRequest::OTHER;
    req.params = [request](const char *name, std::string &value) {
      if (!request->hasArg(name))
        return false;
      value = request->arg(name);
      return true;
    };
    req.header = [request](const char *name) { return request->get_header(name).value_or(std::string()); };
    // Only this request's body: one cut off by a broken connection never reached handleRequest().
    const std::string type = request->get_header("Content-Type").value_or(std::string());
    const bool raw_body = request->method() == HTTP_POST && request->contentLength() > 0 &&
                          type.find("application/x-www-form-urlencoded") == std::string::npos;
    if (raw_body && (this->body_too_large_ || this->body_.size() == request->contentLength())) {
      req.body.swap(this->body_);
      req.body_too_large = this->body_too_large_;
    }
    this->body_.clear();
    this->body_too_large_ = false;
    HttpResponse resp;
    this->web_->handle_on_worker(req, resp);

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
    // ESPHome's server sends 500 for status codes it doesn't know: give those their own line.
    const char *status_line = resp.status == 202   ? "202 Accepted"
                              : resp.status == 405 ? "405 Method Not Allowed"
                              : resp.status == 413 ? "413 Content Too Large"
                              : resp.status == 503 ? "503 Service Unavailable"
                                                   : nullptr;
    if (status_line != nullptr)
      httpd_resp_set_status(*request, status_line);
    if (resp.allow != nullptr)
      out->addHeader("Allow", resp.allow);
    if (!resp.link.empty())
      out->addHeader("Link", resp.link.c_str());  // resp outlives send()
    if (!resp.disposition.empty())
      out->addHeader("Content-Disposition", resp.disposition.c_str());
    request->send(out);
  }

 protected:
  RidenWeb *web_;
  bool secure_;  // for the HTTPS server
  std::string body_;
  bool body_too_large_{false};
#ifdef USE_RIDEN_WEB_UPLOAD
  bool upload_{false};  // this request's body is a firmware file
#endif
};

void RidenWeb::setup() {
  this->boot_id_ = random_uint32() & 0x7FFFFFFF;  // fits a JSON number on every client
  this->init_hardware_();
  this->init_temperature_();
  this->load_led_();
  this->load_services_();
  this->init_history_();
#ifdef USE_RIDEN_WEB_UPLOAD
  this->init_upload_();
#endif
#ifdef USE_UPDATE
  this->init_update_();
#endif
#ifdef USE_OTA_STATE_LISTENER
  ota::get_global_ota_callback()->add_global_state_listener(this);
#endif
  this->load_hotspot_();
  this->load_access_();
#ifdef USE_LOG_LISTENERS
  if (logger::global_logger != nullptr)
    logger::global_logger->add_log_callback(
        this, [](void *self, uint8_t level, const char *tag, const char *message, size_t message_len) {
          static_cast<RidenWeb *>(self)->on_log_(level, message, message_len);
        });
#endif
  TaskHandle_t worker = nullptr;
  if (xTaskCreate(RidenWeb::worker_task_, "riden_web", WORKER_STACK_SIZE, this, tskIDLE_PRIORITY + 5, &worker) ==
      pdPASS) {
    this->worker_ = worker;
  } else {
    ESP_LOGW(TAG, "No worker task; requests run on the HTTP server's own stack");
  }
  auto *base = web_server_base::global_web_server_base;
#ifdef USE_WEBSERVER_AUTH
  if (this->username_ != nullptr) {
    base->set_auth_username(this->username_);
    base->set_auth_password(this->password_);
  } else if (this->login_on_) {
    base->set_auth_username(LOGIN_USER);
    base->set_auth_password(this->hotspot_password_);
  }
#endif
  // add_handler() applies ESPHome's origin check (blocks cross-site POSTs) and web_server auth.
  // Registered now, ahead of the captive portal's handler; first match wins.
  base->add_handler(new RidenWebHandler(this, false));  // NOLINT(cppcoreguidelines-owning-memory)
#ifdef USE_RIDEN_WEB_HTTPS
  // The same checks for HTTPS. A handler of its own: it keeps the request's body while that arrives.
  this->https_.setup(new web_server_base::internal::GuardMiddlewareHandler(  // NOLINT(cppcoreguidelines-owning-memory)
                         new RidenWebHandler(this, true)),                   // NOLINT(cppcoreguidelines-owning-memory)
                     this->vendor_authority_);
#endif
  this->load_http_();
#ifdef USE_WIFI
  // WiFi hasn't loaded its stored network yet.
  this->wifi_from_yaml_ = wifi::global_wifi_component->has_sta();
  this->load_ip_();
#endif
}

// Called from loop(): the network stack is up by then (WiFi sets up after us).
// HTTP listens unless it was turned off. Even then it does on the dongle's hotspot, whose address no
// certificate can prove to a new phone, and if HTTPS doesn't run for a minute, so nobody is locked out.
void RidenWeb::update_http_(uint32_t now) {
  bool wanted = this->http_on_;
#ifdef USE_RIDEN_WEB_HTTPS
  if (!wanted) {
    if (this->https_.running() || !network::is_connected())
      this->http_not_needed_ms_ = now;
    wanted = now - this->http_not_needed_ms_ > 60000;
#ifdef USE_WIFI
    wanted = wanted || (wifi::global_wifi_component != nullptr && wifi::global_wifi_component->is_ap_active());
#endif
  }
#else
  wanted = true;
#endif
  if (wanted == this->http_listening_)
    return;
  this->http_listening_ = wanted;
  // Counted: the captive portal keeps the server up for as long as it needs it.
  if (wanted) {
    web_server_base::global_web_server_base->init();
  } else {
    web_server_base::global_web_server_base->deinit();
  }
}

#endif  // USE_ESP32

// ---------------------------------------------------------------------------
// Host (Linux) build: tiny blocking HTTP/1.0 server, for tests only
// ---------------------------------------------------------------------------
#ifdef USE_HOST

void RidenWeb::setup() {
  this->boot_id_ = random_uint32() & 0x7FFFFFFF;  // fits a JSON number on every client
  this->init_hardware_();
  this->init_temperature_();
  this->load_led_();
  this->load_services_();
  this->init_history_();
#ifdef USE_RIDEN_WEB_UPLOAD
  this->init_upload_();
#endif
#ifdef USE_UPDATE
  this->init_update_();
#endif
#ifdef USE_OTA_STATE_LISTENER
  ota::get_global_ota_callback()->add_global_state_listener(this);
#endif
  this->load_hotspot_();
  this->load_access_();
#ifdef USE_LOG_LISTENERS
  if (logger::global_logger != nullptr)
    logger::global_logger->add_log_callback(
        this, [](void *self, uint8_t level, const char *tag, const char *message, size_t message_len) {
          static_cast<RidenWeb *>(self)->on_log_(level, message, message_len);
        });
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

// What web_server_base's guard does on the ESP32.
bool RidenWeb::host_login_ok_(const HttpRequest &request) const {
  if (!this->login_on_)
    return true;
  const std::string pair = std::string(LOGIN_USER) + ":" + this->hotspot_password_;
  return request.header("Authorization") ==
         "Basic " + base64_encode(reinterpret_cast<const uint8_t *>(pair.data()), pair.size());
}

void RidenWeb::host_server_poll_() {
  int fd = ::accept(this->listen_fd_, nullptr, nullptr);
  if (fd < 0)
    return;
  timeval tv{0, 200000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  std::string req;
  char buf[1024];
  size_t head_end;
  while ((head_end = req.find("\r\n\r\n")) == std::string::npos && req.size() < 8192) {
    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    if (n <= 0)
      break;
    req.append(buf, n);
  }
  size_t sp1 = req.find(' ');
  size_t sp2 = sp1 == std::string::npos ? std::string::npos : req.find(' ', sp1 + 1);
  if (sp2 == std::string::npos || head_end == std::string::npos) {
    ::close(fd);
    return;
  }
  // Header lines, names lower-cased.
  std::map<std::string, std::string> headers;
  for (size_t pos = req.find("\r\n") + 2; pos < head_end;) {
    size_t eol = req.find("\r\n", pos);
    std::string line = req.substr(pos, eol - pos);
    pos = eol + 2;
    size_t colon = line.find(':');
    if (colon == std::string::npos)
      continue;
    std::string name = line.substr(0, colon);
    for (auto &c : name)
      c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    size_t v = line.find_first_not_of(' ', colon + 1);
    headers[name] = v == std::string::npos ? "" : line.substr(v);
  }
  HttpRequest request;
  const std::string method = req.substr(0, sp1);
  request.method = method == "POST" ? HttpRequest::POST : method == "GET" ? HttpRequest::GET : HttpRequest::OTHER;
  request.header = [&headers](const char *name) {
    std::string key = name;
    for (auto &c : key)
      c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    auto it = headers.find(key);
    return it == headers.end() ? std::string() : it->second;
  };
  if (!this->host_login_ok_(request)) {
    const char *reply = "HTTP/1.0 401 X\r\nWWW-Authenticate: Basic realm=\"Login Required\"\r\nContent-Length: 0\r\n\r\n";
    ::send(fd, reply, strlen(reply), MSG_NOSIGNAL);
    ::shutdown(fd, SHUT_WR);
    while (::recv(fd, buf, sizeof(buf), 0) > 0) {
    }
    ::close(fd);
    return;
  }
  const size_t length = strtoul(request.header("Content-Length").c_str(), nullptr, 10);
#ifdef USE_RIDEN_WEB_UPLOAD
  std::string upload_sub, upload_prefix;
  const std::string upload_path = req.substr(sp1 + 1, std::min(req.find('?', sp1), sp2) - sp1 - 1);
  if (request.method == HttpRequest::POST && length > 0 &&
      this->match(upload_path.c_str(), upload_path.size(), upload_sub, upload_prefix) && is_upload(upload_sub)) {
    // Written as it arrives, like on the ESP32.
    std::string data = req.substr(head_end + 4);
    size_t received = 0;
    while (received < length) {
      if (data.empty()) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
          break;
        data.assign(buf, n);
      }
      this->upload_data(nullptr, reinterpret_cast<uint8_t *>(&data[0]), data.size(), received, length);
      received += data.size();
      data.clear();
    }
    if (received < length) {  // no answer, and no handle() call, as on the ESP32
      ::close(fd);
      return;
    }
  } else
#endif
  if (length > MAX_BODY_SIZE) {
    request.body_too_large = true;
  } else {
    request.body = req.substr(head_end + 4);
    while (request.body.size() < length) {
      ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
      if (n <= 0)
        break;
      request.body.append(buf, n);
    }
    request.body.resize(std::min(request.body.size(), length));
  }
  std::string target = req.substr(sp1 + 1, sp2 - sp1 - 1);
  size_t q = target.find('?');
  std::string path = url_decode(target.substr(0, q));
  std::string query = q == std::string::npos ? "" : target.substr(q + 1);
  // A form body (the web UI's requests) adds its parameters to the query's.
  if (request.header("Content-Type").find("application/x-www-form-urlencoded") != std::string::npos) {
    query += (query.empty() ? "" : "&") + request.body;
    request.body.clear();
  }

  request.params = [&query](const char *name, std::string &value) {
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
  if (this->match(path.c_str(), path.size(), request.sub, request.prefix)) {
#ifdef USE_RIDEN_WEB_UPLOAD
    if (!is_upload(request.sub))
      this->upload_abandon(nullptr);
#endif
    this->handle(request, resp);
  } else {
    resp.status = 404;
    resp.body = "not found";
  }
  std::string head = "HTTP/1.0 " + std::to_string(resp.status) + " X\r\nConnection: close\r\n";
  if (!resp.location.empty())
    head += "Location: " + resp.location + "\r\n";
  if (resp.allow != nullptr)
    head += std::string("Allow: ") + resp.allow + "\r\n";
  if (!resp.link.empty())
    head += "Link: " + resp.link + "\r\n";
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
