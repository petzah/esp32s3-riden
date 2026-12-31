import esphome.codegen as cg
from esphome.components import update
import esphome.config_validation as cv
from esphome.const import CONF_SOURCE

fake_update_ns = cg.esphome_ns.namespace("fake_update")
FakeUpdate = fake_update_ns.class_("FakeUpdate", update.UpdateEntity, cg.PollingComponent)

CONF_LATEST_FILE = "latest_file"

CONFIG_SCHEMA = update.update_schema(FakeUpdate).extend(
    {cv.Required(CONF_LATEST_FILE): cv.string, cv.Required(CONF_SOURCE): cv.url}
).extend(cv.polling_component_schema("never"))


async def to_code(config):
    var = await update.new_update(config)
    await cg.register_component(var, config)
    cg.add(var.set_source_url(config[CONF_SOURCE]))
    cg.add(var.set_latest_file(config[CONF_LATEST_FILE]))
