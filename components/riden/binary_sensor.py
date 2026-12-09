import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_CONNECTIVITY,
    DEVICE_CLASS_LOCK,
    DEVICE_CLASS_PROBLEM,
    ENTITY_CATEGORY_DIAGNOSTIC,
)

from . import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA

CONF_CONNECTED = "connected"
CONF_CONSTANT_CURRENT = "constant_current"
CONF_OVER_VOLTAGE_PROTECTION = "over_voltage_protection"
CONF_OVER_CURRENT_PROTECTION = "over_current_protection"
CONF_KEYPAD_LOCKED = "keypad_locked"
CONF_BATTERY_MODE = "battery_mode"

BINARY_SENSORS = {
    CONF_CONNECTED: binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_CONNECTIVITY,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    CONF_CONSTANT_CURRENT: binary_sensor.binary_sensor_schema(
        icon="mdi:current-dc",
    ),
    CONF_OVER_VOLTAGE_PROTECTION: binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
    ),
    CONF_OVER_CURRENT_PROTECTION: binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_PROBLEM,
    ),
    CONF_KEYPAD_LOCKED: binary_sensor.binary_sensor_schema(
        icon="mdi:lock",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    CONF_BATTERY_MODE: binary_sensor.binary_sensor_schema(
        icon="mdi:battery-charging",
    ),
}

CONFIG_SCHEMA = RIDEN_COMPONENT_SCHEMA.extend(
    {cv.Optional(key): schema for key, schema in BINARY_SENSORS.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    for key in BINARY_SENSORS:
        if key in config:
            sens = await binary_sensor.new_binary_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_binary_sensor")(sens))
