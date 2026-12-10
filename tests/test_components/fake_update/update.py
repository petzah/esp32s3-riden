import esphome.codegen as cg
from esphome.components import update
import esphome.config_validation as cv

fake_update_ns = cg.esphome_ns.namespace("fake_update")
FakeUpdate = fake_update_ns.class_("FakeUpdate", update.UpdateEntity, cg.Component)

CONF_LATEST_FILE = "latest_file"

CONFIG_SCHEMA = update.update_schema(FakeUpdate).extend(
    {cv.Required(CONF_LATEST_FILE): cv.string}
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = await update.new_update(config)
    await cg.register_component(var, config)
    cg.add(var.set_latest_file(config[CONF_LATEST_FILE]))
