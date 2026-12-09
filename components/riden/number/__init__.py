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

# key: (register, scale, min, max, step) -- max/step defaults suit the RD6030
# (60 V / 30 A, 0.01 resolution); override them in YAML for other models.
NUMBERS = {
    CONF_VOLTAGE_SETPOINT: (8, Scale.VOLTAGE, 0.0, 60.0, 0.01),
    CONF_CURRENT_SETPOINT: (9, Scale.CURRENT, 0.0, 30.0, 0.01),
    CONF_OVER_VOLTAGE_PROTECTION: (82, Scale.VOLTAGE, 0.0, 62.0, 0.01),
    CONF_OVER_CURRENT_PROTECTION: (83, Scale.CURRENT, 0.0, 31.0, 0.01),
    CONF_BACKLIGHT: (72, Scale.RAW, 0, 5, 1),
}


def _schema(key, unit=None, device_class=None, icon=None, category=None):
    _, _, min_v, max_v, step = NUMBERS[key]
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
            cv.Optional(CONF_MAX_VALUE, default=max_v): cv.float_,
            cv.Optional(CONF_STEP, default=step): cv.positive_float,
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
    for key, (register, scale, _, _, _) in NUMBERS.items():
        if key not in config:
            continue
        conf = config[key]
        var = await number.new_number(
            conf,
            min_value=conf[CONF_MIN_VALUE],
            max_value=conf[CONF_MAX_VALUE],
            step=conf[CONF_STEP],
        )
        cg.add(var.set_parent(hub))
        cg.add(var.set_register(register))
        cg.add(var.set_scale(scale))
        if key in (CONF_OVER_VOLTAGE_PROTECTION, CONF_OVER_CURRENT_PROTECTION):
            # The limit in force may live in a recalled preset: read the presets too.
            cg.add(var.set_protection(key == CONF_OVER_CURRENT_PROTECTION))
            cg.add(hub.set_poll_presets(True))
        cg.add(hub.add_listener(var))
