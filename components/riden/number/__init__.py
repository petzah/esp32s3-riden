import esphome.codegen as cg
from esphome.components import number
import esphome.config_validation as cv
from esphome.const import (
    CONF_MAX_VALUE,
    CONF_MIN_VALUE,
    CONF_MODE,
    CONF_STEP,
    DEVICE_CLASS_CURRENT,
    DEVICE_CLASS_VOLTAGE,
    ENTITY_CATEGORY_CONFIG,
    UNIT_AMPERE,
    UNIT_VOLT,
)

from .. import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA, RidenListener, Scale, riden_ns

RidenNumber = riden_ns.class_("RidenNumber", number.Number, RidenListener)

CONF_VOLTAGE_SETPOINT = "voltage_setpoint"
CONF_CURRENT_SETPOINT = "current_setpoint"
CONF_OVER_VOLTAGE_PROTECTION = "over_voltage_protection"
CONF_OVER_CURRENT_PROTECTION = "over_current_protection"
CONF_BACKLIGHT = "backlight"

NumberKind = riden_ns.enum("NumberKind", is_class=True)

# key: (register, scale, min, max, step, kind). For the voltage/current numbers, max and
# step follow the detected PSU model (number_limits() in riden_protocol.h) unless set in
# YAML; the values here are the start values (those of an RD6030, also used for an
# unknown model).
NUMBERS = {
    CONF_VOLTAGE_SETPOINT: (8, Scale.VOLTAGE, 0.0, 61.2, 0.01, NumberKind.VOLTAGE_SETPOINT),
    CONF_CURRENT_SETPOINT: (9, Scale.CURRENT, 0.0, 30.6, 0.01, NumberKind.CURRENT_SETPOINT),
    CONF_OVER_VOLTAGE_PROTECTION: (82, Scale.VOLTAGE, 0.0, 66.0, 0.01, NumberKind.OVP),
    CONF_OVER_CURRENT_PROTECTION: (83, Scale.CURRENT, 0.0, 33.0, 0.01, NumberKind.OCP),
    CONF_BACKLIGHT: (72, Scale.RAW, 0, 5, 1, None),
}


def _schema(key, unit=None, device_class=None, icon=None, category=None):
    _, _, min_v, _, _, _ = NUMBERS[key]
    kwargs = {}
    if unit:
        kwargs["unit_of_measurement"] = unit
    if device_class:
        kwargs["device_class"] = device_class
    if icon:
        kwargs["icon"] = icon
    if category:
        kwargs["entity_category"] = category
    return number.number_schema(RidenNumber, **kwargs).extend(
        {
            cv.Optional(CONF_MIN_VALUE, default=min_v): cv.float_,
            # Absent: follows the PSU model (voltage/current numbers).
            cv.Optional(CONF_MAX_VALUE): cv.float_,
            cv.Optional(CONF_STEP): cv.positive_float,
            cv.Optional(CONF_MODE, default="BOX"): cv.enum(
                number.NUMBER_MODES, upper=True
            ),
        }
    )


CONFIG_SCHEMA = RIDEN_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_VOLTAGE_SETPOINT): _schema(
            CONF_VOLTAGE_SETPOINT, UNIT_VOLT, DEVICE_CLASS_VOLTAGE
        ),
        cv.Optional(CONF_CURRENT_SETPOINT): _schema(
            CONF_CURRENT_SETPOINT, UNIT_AMPERE, DEVICE_CLASS_CURRENT
        ),
        cv.Optional(CONF_OVER_VOLTAGE_PROTECTION): _schema(
            CONF_OVER_VOLTAGE_PROTECTION,
            UNIT_VOLT,
            DEVICE_CLASS_VOLTAGE,
            category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional(CONF_OVER_CURRENT_PROTECTION): _schema(
            CONF_OVER_CURRENT_PROTECTION,
            UNIT_AMPERE,
            DEVICE_CLASS_CURRENT,
            category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional(CONF_BACKLIGHT): _schema(
            CONF_BACKLIGHT, icon="mdi:brightness-6", category=ENTITY_CATEGORY_CONFIG
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    for key, (register, scale, _, max_v, step, kind) in NUMBERS.items():
        if key not in config:
            continue
        conf = config[key]
        var = await number.new_number(
            conf,
            min_value=conf[CONF_MIN_VALUE],
            max_value=conf.get(CONF_MAX_VALUE, max_v),
            step=conf.get(CONF_STEP, step),
        )
        if kind is not None and (CONF_MAX_VALUE not in conf or CONF_STEP not in conf):
            cg.add(var.set_auto_limits(kind, CONF_MAX_VALUE not in conf, CONF_STEP not in conf))
        cg.add(var.set_parent(hub))
        cg.add(var.set_register(register))
        cg.add(var.set_scale(scale))
        if key in (CONF_OVER_VOLTAGE_PROTECTION, CONF_OVER_CURRENT_PROTECTION):
            # The limit in force may live in a recalled preset: read the presets too.
            cg.add(var.set_protection(key == CONF_OVER_CURRENT_PROTECTION))
            cg.add(hub.set_poll_presets(True))
        cg.add(hub.add_listener(var))
