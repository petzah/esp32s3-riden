import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG

from .. import CONF_RIDEN_ID, RIDEN_COMPONENT_SCHEMA, RidenListener, riden_ns

RidenSwitch = riden_ns.class_("RidenSwitch", switch.Switch, RidenListener)
RidenRemoteControlSwitch = riden_ns.class_(
    "RidenRemoteControlSwitch", switch.Switch, RidenListener
)

# Off = the dongle stops polling so the PSU releases its front-panel keypad lock.
CONF_REMOTE_CONTROL = "remote_control"

CONF_OUTPUT = "output"
CONF_BUZZER = "buzzer"
CONF_OUTPUT_ON_BOOT = "output_on_boot"
CONF_BOOT_LOGO = "boot_logo"
CONF_CONFIRM_PRESET_RECALL = "confirm_preset_recall"
CONF_KEEP_OUTPUT_ON_RECALL = "keep_output_on_recall"

# key: (register, icon, entity_category)
SWITCHES = {
    CONF_OUTPUT: (18, "mdi:power", None),
    CONF_BUZZER: (69, "mdi:volume-high", ENTITY_CATEGORY_CONFIG),
    CONF_OUTPUT_ON_BOOT: (68, "mdi:power-settings", ENTITY_CATEGORY_CONFIG),
    CONF_BOOT_LOGO: (70, "mdi:image", ENTITY_CATEGORY_CONFIG),
    CONF_CONFIRM_PRESET_RECALL: (66, "mdi:check-decagram", ENTITY_CATEGORY_CONFIG),
    CONF_KEEP_OUTPUT_ON_RECALL: (67, "mdi:power-plug", ENTITY_CATEGORY_CONFIG),
}


def _schema(icon, category):
    # State always comes from the PSU; never restore/re-apply it on ESP boot.
    kwargs = {"icon": icon, "default_restore_mode": "DISABLED"}
    if category:
        kwargs["entity_category"] = category
    return switch.switch_schema(RidenSwitch, **kwargs)


CONFIG_SCHEMA = RIDEN_COMPONENT_SCHEMA.extend(
    {
        **{
            cv.Optional(key): _schema(icon, category)
            for key, (_, icon, category) in SWITCHES.items()
        },
        cv.Optional(CONF_REMOTE_CONTROL): switch.switch_schema(
            RidenRemoteControlSwitch,
            icon="mdi:remote",
            default_restore_mode="DISABLED",
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_RIDEN_ID])
    for key, (register, _, _) in SWITCHES.items():
        if key not in config:
            continue
        var = await switch.new_switch(config[key])
        cg.add(var.set_parent(hub))
        cg.add(var.set_register(register))
        cg.add(hub.add_listener(var))
    if CONF_REMOTE_CONTROL in config:
        var = await switch.new_switch(config[CONF_REMOTE_CONTROL])
        cg.add(var.set_parent(hub))
        cg.add(hub.add_listener(var))
