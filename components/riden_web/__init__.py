"""Web UI for a Riden RD60xx power supply, served by the dongle itself."""

import gzip
from pathlib import Path
import re

import esphome.codegen as cg
from esphome.components import ota, sensor, update
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PASSWORD, CONF_PATH, CONF_PORT, CONF_SOURCE, CONF_URL, CONF_USERNAME
from esphome.core import CORE
import esphome.final_validate as fv
from esphome.helpers import cpp_string_escape

from ..riden import CONF_RIDEN_ID, Riden

CODEOWNERS = []
DEPENDENCIES = ["riden"]


def AUTO_LOAD():
    # On ESP32 the page is served by ESPHome's shared web server; the host
    # (Linux) build used for tests has a built-in minimal server instead.
    # json: ArduinoJson parses the API and MCP request bodies.
    return ["web_server_base", "json"] if CORE.is_esp32 else ["json"]


riden_web_ns = cg.esphome_ns.namespace("riden_web")
RidenWeb = riden_web_ns.class_("RidenWeb", cg.Component)

INDEX_HTML = Path(__file__).parent / "web" / "index.html"
# Certificate (public) of the authority that endorses the project's own dongles: tools/dongle_ca.py.
VENDOR_CA = Path(__file__).parent / "dongle_ca_cert.pem"
# Connections HTTPS keeps open: MAX_CONNECTIONS in https_server.cpp.
HTTPS_CLIENTS = 3
# The update server (cloudflare/) and the releases it passes on.
PROJECT_UPDATE_SERVER = "https://riden.znik.uk"
PROJECT_RELEASES = "https://github.com/petzah/esp32s3-riden/"


def _validate_path(value):
    value = cv.string_strict(value)
    if not value.startswith("/"):
        raise cv.Invalid("path must start with '/'")
    value = value.rstrip("/")
    if any(c in value for c in "?#% "):
        raise cv.Invalid("path may not contain '?', '#', '%' or spaces")
    return value  # "" means the root


def _validate_release_board(value):
    value = cv.string_strict(value)
    if not re.fullmatch(r"[a-z0-9-]+", value):
        raise cv.Invalid("use the board's name in the releases, e.g. xiao-c6")
    return value


def _register_sockets(config):
    if CORE.is_esp32:
        from esphome.components import web_server_base

        # The page polls the API; allow a couple of browser connections.
        web_server_base.add_httpd_clients(2, "riden_web")
        if CONF_MCP in config:
            # An MCP client (AI assistant) keeps its own connection open.
            web_server_base.add_httpd_clients(1, "riden_web_mcp")
        if config[CONF_HTTPS]:
            from esphome.components import socket

            socket.consume_sockets(HTTPS_CLIENTS, "riden_web_https")(config)
            socket.consume_sockets(1, "riden_web_https", socket.SocketType.TCP_LISTEN)(config)
            # The control sockets of its ESP-IDF server.
            socket.consume_sockets(2, "riden_web_https", socket.SocketType.UDP)(config)
    return config


CONF_UPDATE_ID = "update_id"
CONF_BOARD = "board"
CONF_UPDATE_SERVER = "update_server"
CONF_TEMPERATURE_ID = "temperature_id"
CONF_FIRMWARE_UPLOAD = "firmware_upload"
CONF_RGB_LED = "rgb_led"
CONF_HTTPS = "https"
CONF_REQUIRE_PASSWORD = "require_password"
CONF_MCP = "mcp"
CONF_READ_ONLY = "read_only"
CONF_MAX_VOLTAGE = "max_voltage"
CONF_MAX_CURRENT = "max_current"
CONF_HISTORY = "history"
CONF_INTERVAL = "interval"
CONF_LENGTH = "length"
CONF_AGGREGATE = "aggregate"
# Same bound as HISTORY_MAX_SAMPLES in history.h (about 80 KB of RAM).
HISTORY_MAX_SAMPLES = 2880
# Same bound as AGGREGATE_MAX_SAMPLES in history.h (about 35 KB of RAM).
AGGREGATE_MAX_SAMPLES = 720


def _samples(config):
    interval = config[CONF_INTERVAL].total_milliseconds
    return config[CONF_LENGTH].total_milliseconds // interval if interval else 0


def _validate_history(max_samples):
    def validate(config):
        interval = config[CONF_INTERVAL].total_milliseconds
        if interval == 0:
            return config
        if interval < 1000:
            raise cv.Invalid("history interval must be 0s (off) or at least 1s", path=[CONF_INTERVAL])
        samples = _samples(config)
        if not 1 <= samples <= max_samples:
            raise cv.Invalid(
                f"history length / interval gives {samples} samples; allowed 1..{max_samples}",
                path=[CONF_LENGTH],
            )
        return config

    return validate


# Measurement history kept in RAM only (never written to flash), so a page opened
# later can show what happened while no page was open. Lost when the dongle restarts.
# The aggregates (average, lowest and highest per interval) are for the 6 h to 24 h charts.
AGGREGATE_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Optional(CONF_INTERVAL, default="5min"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_LENGTH, default="24h"): cv.positive_time_period_milliseconds,
        }
    ),
    _validate_history(AGGREGATE_MAX_SAMPLES),
)
HISTORY_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Optional(CONF_INTERVAL, default="5s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_LENGTH, default="2h"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_AGGREGATE, default={}): AGGREGATE_SCHEMA,
        }
    ),
    _validate_history(HISTORY_MAX_SAMPLES),
)

# MCP server for AI assistants at <path>/mcp. Absent: off.
MCP_SCHEMA = cv.Schema(
    {
        # Only the reading tools (status, presets, history).
        cv.Optional(CONF_READ_ONLY, default=False): cv.boolean,
        # Setpoints (and presets) above these are refused, below the PSU's own rating.
        cv.Optional(CONF_MAX_VOLTAGE): cv.All(cv.voltage, cv.float_range(min=0, min_included=False)),
        cv.Optional(CONF_MAX_CURRENT): cv.All(cv.current, cv.float_range(min=0, min_included=False)),
    }
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(RidenWeb),
            cv.GenerateID(CONF_RIDEN_ID): cv.use_id(Riden),
            cv.Optional(CONF_PATH, default="/"): _validate_path,
            cv.Inclusive(CONF_USERNAME, "auth"): cv.string_strict,
            cv.Inclusive(CONF_PASSWORD, "auth"): cv.string_strict,
            # Log in with the password chosen on the page (user "admin"); it is the hotspot's too. A
            # new dongle stays locked until one is set, one already in use gets a reminder.
            cv.Optional(CONF_REQUIRE_PASSWORD, default=False): cv.boolean,
            # Host (test) builds only; on ESP32 the web_server_base port applies.
            cv.Optional(CONF_PORT, default=8080): cv.port,
            cv.Optional(CONF_HISTORY, default={}): HISTORY_SCHEMA,
            # Update entity (e.g. `update: platform: http_request`) for the web UI's
            # one-click firmware update.
            cv.Optional(CONF_UPDATE_ID): cv.use_id(update.UpdateEntity),
            # The project's update server. It counts the checks, without anything that tells who asks, and passes
            # on the latest release from GitHub. No url: only the update entity's own source (GitHub).
            cv.Optional(CONF_UPDATE_SERVER): cv.Schema(
                {
                    cv.Required(CONF_URL): cv.Any("", cv.url),
                    # The board's name in the releases, e.g. xiao-c6.
                    cv.Required(CONF_BOARD): _validate_release_board,
                }
            ),
            # Name of the board this build is for, shown in the Dongle tab and the API.
            cv.Optional(CONF_BOARD): cv.string_strict,
            # A temperature sensor on the dongle's board, for the page and the API. Hidden (also in Home
            # Assistant) if it doesn't answer at the start: not every carrier has one.
            cv.Optional(CONF_TEMPERATURE_ID): cv.use_id(sensor.Sensor),
            # The board has a colour status LED: the page offers to swap its red and green.
            cv.Optional(CONF_RGB_LED, default=False): cv.boolean,
            # Serve the page over HTTPS as well (port 443), with a certificate the dongle makes itself.
            # HTTP can be turned off on the page then. ESP32 only.
            cv.Optional(CONF_HTTPS, default=True): cv.boolean,
            # Installing a firmware file from the browser. Default: on if updates must be signed or
            # the page has a login (else anyone on the network could install any firmware).
            cv.Optional(CONF_FIRMWARE_UPLOAD): cv.boolean,
            cv.Optional(CONF_MCP): MCP_SCHEMA,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on(["esp32", "host"]),
    _register_sockets,
)


def _firmware_upload(config, full):
    """Whether the page may upload firmware (the default depends on the rest of the config)."""
    wanted = config.get(CONF_FIRMWARE_UPLOAD)
    if "ota" not in full:  # nothing that could write it to flash
        if wanted:
            raise cv.Invalid("firmware_upload needs an 'ota:' section", path=[CONF_FIRMWARE_UPLOAD])
        return False
    if wanted is not None:
        return wanted
    advanced = full.get("esp32", {}).get("framework", {}).get("advanced", {})
    # require_password doesn't count: a dongle already in use may have no password yet.
    login = CONF_USERNAME in config or "auth" in full.get("web_server", {})
    return CORE.is_host or login or bool(advanced.get("signed_ota_verification"))


def _check_update_server(config, full):
    """The project's server only has the project's releases: a fork would be offered images it refuses."""
    url = config.get(CONF_UPDATE_SERVER, {}).get(CONF_URL, "")
    if not url.startswith(PROJECT_UPDATE_SERVER):
        return
    for entry in full.get("update", []):
        if entry[CONF_ID] == config.get(CONF_UPDATE_ID) and not entry.get(CONF_SOURCE, PROJECT_RELEASES).startswith(PROJECT_RELEASES):
            raise cv.Invalid(
                f"{PROJECT_UPDATE_SERVER} only has the releases of {PROJECT_RELEASES}. With your own releases "
                "(update_manifest), remove it: 'update_server: \"\"' in the substitutions.",
                path=[CONF_UPDATE_SERVER],
            )


def _final_validate(config):
    full = fv.full_config.get()
    _firmware_upload(config, full)
    _check_update_server(config, full)
    web_server = full.get("web_server")
    if web_server is not None and config[CONF_PATH] == "":
        raise cv.Invalid(
            "ESPHome's 'web_server' already serves '/'. Either remove 'web_server' "
            "or give the Riden UI its own path, e.g. 'path: /psu'.",
            path=[CONF_PATH],
        )
    if web_server is not None and "auth" in web_server and CONF_USERNAME in config:
        raise cv.Invalid(
            "'web_server' and 'riden_web' share one login; configure it in 'web_server: auth:' only.",
            path=[CONF_USERNAME],
        )
    if config[CONF_REQUIRE_PASSWORD]:
        if CONF_USERNAME in config:
            raise cv.Invalid(
                "Use either username/password (fixed in the firmware) or require_password (chosen on the page).",
                path=[CONF_REQUIRE_PASSWORD],
            )
        if web_server is not None and "auth" in web_server:
            raise cv.Invalid(
                "'web_server: auth:' already sets the login; remove it or require_password.",
                path=[CONF_REQUIRE_PASSWORD],
            )
    if CONF_USERNAME in config and not CORE.is_esp32:
        raise cv.Invalid("username/password are only supported on ESP32", path=[CONF_USERNAME])
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _add_https(var):
    from esphome.components import esp32

    cg.add_define("USE_RIDEN_WEB_HTTPS")
    esp32.include_builtin_idf_component("esp_https_server")
    esp32.request_tls()
    esp32.require_mbedtls_tls_server()
    esp32.add_idf_sdkconfig_option("CONFIG_ESP_HTTPS_SERVER_ENABLE", True)
    # TLS buffers only while a request needs them: about 5 instead of 40 KB of RAM per open connection.
    esp32.add_idf_sdkconfig_option("CONFIG_MBEDTLS_DYNAMIC_BUFFER", True)
    if VENDOR_CA.exists():
        cg.add_global(
            cg.RawStatement(f"static const char RIDEN_WEB_VENDOR_CA[] = {cpp_string_escape(VENDOR_CA.read_text())};")
        )
        cg.add(var.set_vendor_authority(cg.RawExpression("RIDEN_WEB_VENDOR_CA")))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    cg.add(var.set_parent(hub))
    cg.add(hub.set_poll_presets(True))
    cg.add(var.set_base_path(config[CONF_PATH]))
    if CONF_BOARD in config:
        # The marker lets the page read the board's name out of a firmware file before uploading it.
        marker = "riden-board:"
        cg.add_global(
            cg.RawStatement(
                f"static const char RIDEN_WEB_BOARD[] = {cpp_string_escape(marker + config[CONF_BOARD])};"
            )
        )
        cg.add(var.set_board(cg.RawExpression(f"RIDEN_WEB_BOARD + {len(marker)}")))
    if CONF_TEMPERATURE_ID in config:
        cg.add_define("USE_RIDEN_WEB_TEMPERATURE")
        temperature = await cg.get_variable(config[CONF_TEMPERATURE_ID])
        cg.add(var.set_temperature(temperature, temperature))
    cg.add(var.set_rgb_led(config[CONF_RGB_LED]))
    if _firmware_upload(config, CORE.config):
        cg.add_define("USE_RIDEN_WEB_UPLOAD")
    if CONF_USERNAME in config:
        # Enforced by web_server_base's guard for every page it serves (Basic auth).
        cg.add_define("USE_WEBSERVER_AUTH")
        cg.add(var.set_credentials(config[CONF_USERNAME], config[CONF_PASSWORD]))
    if config[CONF_REQUIRE_PASSWORD]:
        cg.add(var.set_require_password(True))
        if CORE.is_esp32:
            cg.add_define("USE_WEBSERVER_AUTH")
    if CORE.is_host:
        cg.add(var.set_port(config[CONF_PORT]))
    elif config[CONF_HTTPS]:
        _add_https(var)
    history = config[CONF_HISTORY]
    cg.add(var.set_history(history[CONF_INTERVAL].total_milliseconds, _samples(history)))
    aggregate = history[CONF_AGGREGATE]
    cg.add(var.set_aggregates(aggregate[CONF_INTERVAL].total_milliseconds, _samples(aggregate)))

    if "web_server" not in CORE.config:
        # captive_portal always pulls in ESPHome's HTTP firmware upload (POST /update).
        # Without web_server nothing sets this flag, and the upload would be open,
        # unauthenticated and unencrypted, on the normal network. With it, uploads only
        # work while the (password-protected) setup hotspot is active.
        cg.add_define("USE_WEBSERVER_OTA_DISABLED")

    data = gzip.compress(INDEX_HTML.read_bytes(), compresslevel=9, mtime=0)
    array = ",".join(str(b) for b in data)
    cg.add_global(
        cg.RawStatement(f"static const uint8_t RIDEN_WEB_INDEX_GZ[{len(data)}] = {{{array}}};")
    )
    cg.add(var.set_index(cg.RawExpression("RIDEN_WEB_INDEX_GZ"), len(data)))
    if "logger" in CORE.config:
        # The Debug section of the page shows the recent log.
        from esphome.components.logger import request_log_listener

        request_log_listener()
    if CONF_MCP in config:
        mcp = config[CONF_MCP]
        cg.add(
            var.set_mcp(
                mcp[CONF_READ_ONLY],
                mcp.get(CONF_MAX_VOLTAGE, 0.0),
                mcp.get(CONF_MAX_CURRENT, 0.0),
            )
        )
    if CONF_UPDATE_ID in config:
        upd = await cg.get_variable(config[CONF_UPDATE_ID])
        cg.add(var.set_update(upd))
        server = config.get(CONF_UPDATE_SERVER)
        if server is not None and server[CONF_URL]:
            cg.add(var.set_update_server(server[CONF_URL].rstrip("/"), server[CONF_BOARD]))
    # Show the progress of any firmware upload (only takes effect with ota:).
    ota.request_ota_state_listeners()
