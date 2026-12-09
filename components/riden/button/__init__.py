import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG

from .. import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA, riden_ns

RidenSyncClockButton = riden_ns.class_("RidenSyncClockButton", button.Button)

CONF_SYNC_CLOCK = "sync_clock"

CONFIG_SCHEMA = RIDEN_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_SYNC_CLOCK): button.button_schema(
            RidenSyncClockButton,
            icon="mdi:clock-check-outline",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    if CONF_SYNC_CLOCK in config:
        var = await button.new_button(config[CONF_SYNC_CLOCK])
        cg.add(var.set_parent(hub))
