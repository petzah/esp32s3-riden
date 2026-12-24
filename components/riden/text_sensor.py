import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA

CONF_MODEL = "model"
CONF_FIRMWARE_VERSION = "firmware_version"
CONF_SERIAL_NUMBER = "serial_number"
CONF_STATUS = "status"

TEXT_SENSORS = {
    CONF_MODEL: text_sensor.text_sensor_schema(
        icon="mdi:power-plug", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
    ),
    CONF_FIRMWARE_VERSION: text_sensor.text_sensor_schema(
        icon="mdi:chip", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
    ),
    CONF_SERIAL_NUMBER: text_sensor.text_sensor_schema(
        icon="mdi:identifier", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
    ),
    # Off / CV / CC / OVP / OCP / Disconnected / Front panel (remote control paused) / Setup mode
    CONF_STATUS: text_sensor.text_sensor_schema(icon="mdi:information-outline"),
}

CONFIG_SCHEMA = RIDEN_COMPONENT_SCHEMA.extend(
    {cv.Optional(key): schema for key, schema in TEXT_SENSORS.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    for key in TEXT_SENSORS:
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_text_sensor")(sens))
