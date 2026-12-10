import logging

import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_CURRENT,
    DEVICE_CLASS_ENERGY,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_AMPERE,
    UNIT_CELSIUS,
    UNIT_VOLT,
    UNIT_WATT,
)

from . import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA

CONF_OUTPUT_VOLTAGE = "output_voltage"
CONF_OUTPUT_CURRENT = "output_current"
CONF_OUTPUT_POWER = "output_power"
CONF_INPUT_VOLTAGE = "input_voltage"
CONF_INTERNAL_TEMPERATURE = "internal_temperature"
CONF_TEMPERATURE = "temperature"  # old name of internal_temperature, still accepted
CONF_PROBE_TEMPERATURE = "probe_temperature"
CONF_BATTERY_VOLTAGE = "battery_voltage"
CONF_CHARGE = "charge"
CONF_ENERGY = "energy"

_LOGGER = logging.getLogger(__name__)

UNIT_AMPERE_HOURS = "Ah"
UNIT_WATT_HOURS = "Wh"

SENSORS = {
    CONF_OUTPUT_VOLTAGE: sensor.sensor_schema(
        unit_of_measurement=UNIT_VOLT,
        accuracy_decimals=2,
        device_class=DEVICE_CLASS_VOLTAGE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_OUTPUT_CURRENT: sensor.sensor_schema(
        unit_of_measurement=UNIT_AMPERE,
        accuracy_decimals=2,
        device_class=DEVICE_CLASS_CURRENT,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_OUTPUT_POWER: sensor.sensor_schema(
        unit_of_measurement=UNIT_WATT,
        accuracy_decimals=2,
        device_class=DEVICE_CLASS_POWER,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_INPUT_VOLTAGE: sensor.sensor_schema(
        unit_of_measurement=UNIT_VOLT,
        accuracy_decimals=2,
        device_class=DEVICE_CLASS_VOLTAGE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_INTERNAL_TEMPERATURE: sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_PROBE_TEMPERATURE: sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_BATTERY_VOLTAGE: sensor.sensor_schema(
        unit_of_measurement=UNIT_VOLT,
        accuracy_decimals=2,
        device_class=DEVICE_CLASS_VOLTAGE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    CONF_CHARGE: sensor.sensor_schema(
        unit_of_measurement=UNIT_AMPERE_HOURS,
        accuracy_decimals=3,
        icon="mdi:battery-charging",
        state_class=STATE_CLASS_TOTAL_INCREASING,
    ),
    CONF_ENERGY: sensor.sensor_schema(
        unit_of_measurement=UNIT_WATT_HOURS,
        accuracy_decimals=3,
        device_class=DEVICE_CLASS_ENERGY,
        state_class=STATE_CLASS_TOTAL_INCREASING,
    ),
}


def _rename_temperature(config):
    """Accept the old `temperature:` key (renamed to `internal_temperature:` after 1.9.0)."""
    if CONF_TEMPERATURE not in config:
        return config
    if CONF_INTERNAL_TEMPERATURE in config:
        raise cv.Invalid(
            f"Use only '{CONF_INTERNAL_TEMPERATURE}' ('{CONF_TEMPERATURE}' is its old name)"
        )
    _LOGGER.warning(
        "riden sensor: '%s' is deprecated, rename it to '%s'", CONF_TEMPERATURE, CONF_INTERNAL_TEMPERATURE
    )
    config = dict(config)
    config[CONF_INTERNAL_TEMPERATURE] = config.pop(CONF_TEMPERATURE)
    return config


CONFIG_SCHEMA = cv.All(
    _rename_temperature,
    RIDEN_COMPONENT_SCHEMA.extend({cv.Optional(key): schema for key, schema in SENSORS.items()}),
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    for key in SENSORS:
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_sensor")(sens))
