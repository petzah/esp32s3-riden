import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv

from .. import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA, RidenListener, riden_ns

RidenPresetSelect = riden_ns.class_(
    "RidenPresetSelect", select.Select, RidenListener
)

CONF_PRESET = "preset"
PRESET_OPTIONS = [f"M{i}" for i in range(1, 10)]

CONFIG_SCHEMA = RIDEN_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_PRESET): select.select_schema(
            RidenPresetSelect, icon="mdi:numeric"
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    if CONF_PRESET in config:
        var = await select.new_select(config[CONF_PRESET], options=PRESET_OPTIONS)
        cg.add(var.set_parent(hub))
        cg.add(hub.add_listener(var))
