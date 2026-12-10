"""Riden RD60xx power supply (RD6006/6012/6018/6024/6030 and P variants) over Modbus RTU."""

import esphome.codegen as cg
from esphome.components import ota, time, uart
import esphome.config_validation as cv
from esphome.const import CONF_ADDRESS, CONF_ID, CONF_TIME_ID

CODEOWNERS = []
DEPENDENCIES = ["uart"]
AUTO_LOAD = ["sensor", "binary_sensor", "text_sensor"]
MULTI_CONF = True

CONF_RIDEN_ID = "riden_id"
CONF_RESPONSE_TIMEOUT = "response_timeout"
CONF_TURNAROUND_TIME = "turnaround_time"
CONF_SETTINGS_POLL_DIVIDER = "settings_poll_divider"
CONF_HA_REPORTING = "ha_reporting"
CONF_REMOTE_CONTROL_ON_BOOT = "remote_control_on_boot"
CONF_RELEASED_CHECK = "released_check"
# Same options and order as HA_REPORT_SECONDS / HA_REPORT_LABELS in riden_protocol.h.
HA_REPORTING = {"off": 0, "1s": 1, "10s": 10, "1min": 60, "10min": 600, "1h": 3600, "24h": 86400}
# Same options and order as RELEASED_CHECK_SECONDS / RELEASED_CHECK_LABELS in riden_protocol.h.
RELEASED_CHECK = {"off": 0, "10s": 10, "1min": 60, "10min": 600}

riden_ns = cg.esphome_ns.namespace("riden")
Riden = riden_ns.class_("Riden", cg.PollingComponent, uart.UARTDevice)
RidenListener = riden_ns.class_("RidenListener")
Scale = riden_ns.enum("Scale", is_class=True)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Riden),
            cv.Optional(CONF_ADDRESS, default=1): cv.int_range(min=1, max=247),
            cv.Optional(
                CONF_RESPONSE_TIMEOUT, default="500ms"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(
                CONF_TURNAROUND_TIME, default="20ms"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_SETTINGS_POLL_DIVIDER, default=10): cv.int_range(
                min=1, max=3600
            ),
            # Polling can be much faster than Home Assistant needs: measurements are
            # reported at most this often. Default only; changeable at runtime.
            cv.Optional(CONF_HA_REPORTING, default="1min"): cv.enum(HA_REPORTING, lower=True),
            # Off (default): after boot the dongle stays silent, so the PSU keypad is
            # usable; turn on Remote Control (HA switch or web UI) to start polling.
            cv.Optional(CONF_REMOTE_CONTROL_ON_BOOT, default=False): cv.boolean,
            # While the keypad is released, read the PSU this often to see whether it answers.
            # Each read locks the PSU keypad for a few seconds. Default only; changeable at runtime.
            cv.Optional(CONF_RELEASED_CHECK, default="off"): cv.enum(RELEASED_CHECK, lower=True),
            cv.Optional(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
        }
    )
    .extend(cv.polling_component_schema("1s"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "riden", require_tx=True, require_rx=True, parity="NONE", stop_bits=1, data_bits=8
)

RIDEN_COMPONENT_SCHEMA = cv.Schema({cv.GenerateID(CONF_RIDEN_ID): cv.use_id(Riden)})


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_address(config[CONF_ADDRESS]))
    cg.add(var.set_response_timeout(config[CONF_RESPONSE_TIMEOUT]))
    cg.add(var.set_turnaround_time(config[CONF_TURNAROUND_TIME]))
    cg.add(var.set_config_poll_divider(config[CONF_SETTINGS_POLL_DIVIDER]))
    cg.add(var.set_ha_report_default(config[CONF_HA_REPORTING]))
    cg.add(var.set_remote_control_on_boot(config[CONF_REMOTE_CONTROL_ON_BOOT]))
    cg.add(var.set_released_check_default(config[CONF_RELEASED_CHECK]))
    # Keep the remote control mode across a firmware update (only takes effect with ota:).
    ota.request_ota_state_listeners()
    if CONF_TIME_ID in config:
        clock = await cg.get_variable(config[CONF_TIME_ID])
        cg.add(var.set_time(clock))
