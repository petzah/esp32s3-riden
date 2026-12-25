"""Facts about the dongle itself for Home Assistant. They don't change while it runs."""

import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import RidenWeb

CONF_RIDEN_WEB_ID = "riden_web_id"

TEXT_SENSORS = {
    # The board this firmware was built for (riden_web: board:)
    "board": "mdi:developer-board",
    # Read from the hardware: "ESP32-S3 (QFN56) v0.2", "4 MB XMC (embedded)"
    "chip": "mdi:chip",
    "flash": "mdi:memory",
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_RIDEN_WEB_ID): cv.use_id(RidenWeb),
        **{
            cv.Optional(key): text_sensor.text_sensor_schema(
                icon=icon, entity_category=ENTITY_CATEGORY_DIAGNOSTIC
            )
            for key, icon in TEXT_SENSORS.items()
        },
    }
)


async def to_code(config):
    web = await cg.get_variable(config[CONF_RIDEN_WEB_ID])
    for key in TEXT_SENSORS:
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(web, f"set_{key}_text_sensor")(sens))
