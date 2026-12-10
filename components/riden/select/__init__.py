import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv

from .. import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA, RidenListener, riden_ns

RidenPresetSelect = riden_ns.class_(
    "RidenPresetSelect", select.Select, RidenListener
)

RidenHaReportSelect = riden_ns.class_(
    "RidenHaReportSelect", select.Select, RidenListener
)

RidenReleasedCheckSelect = riden_ns.class_(
    "RidenReleasedCheckSelect", select.Select, RidenListener
)

CONF_PRESET = "preset"
CONF_HA_REPORTING = "ha_reporting"
PRESET_OPTIONS = [f"M{i}" for i in range(1, 10)]
# Same order as HA_REPORT_LABELS in riden_protocol.h.
HA_REPORT_OPTIONS = ["Off", "1s", "10s", "1min", "10min", "1h", "24h"]
CONF_RELEASED_CHECK = "released_check"
# Same order as RELEASED_CHECK_LABELS in riden_protocol.h.
RELEASED_CHECK_OPTIONS = ["Off", "10s", "1min", "10min"]

CONFIG_SCHEMA = RIDEN_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_PRESET): select.select_schema(
            RidenPresetSelect, icon="mdi:numeric"
        ),
        cv.Optional(CONF_HA_REPORTING): select.select_schema(
            RidenHaReportSelect,
            icon="mdi:home-export-outline",
            entity_category="config",
        ),
        cv.Optional(CONF_RELEASED_CHECK): select.select_schema(
            RidenReleasedCheckSelect,
            icon="mdi:heart-pulse",
            entity_category="config",
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    if CONF_PRESET in config:
        var = await select.new_select(config[CONF_PRESET], options=PRESET_OPTIONS)
        cg.add(var.set_parent(hub))
        cg.add(hub.add_listener(var))
    if CONF_HA_REPORTING in config:
        var = await select.new_select(
            config[CONF_HA_REPORTING], options=HA_REPORT_OPTIONS
        )
        cg.add(var.set_parent(hub))
        cg.add(hub.add_listener(var))
    if CONF_RELEASED_CHECK in config:
        var = await select.new_select(
            config[CONF_RELEASED_CHECK], options=RELEASED_CHECK_OPTIONS
        )
        cg.add(var.set_parent(hub))
        cg.add(hub.add_listener(var))
