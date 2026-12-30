"""The litter box on an MQTT broker: what it says and takes is in docs/MQTT.md.

Home Assistant discovery isn't here yet.
"""

import esphome.codegen as cg
from esphome.components import mqtt
import esphome.config_validation as cv
from esphome.core import CORE
import esphome.final_validate as fv
from esphome.const import CONF_ID, CONF_KEEPALIVE, CONF_MQTT_ID, CONF_TOPIC

from ..litterbox import Litterbox

DEPENDENCIES = ["litterbox", "mqtt"]

CONF_LITTERBOX_ID = "litterbox_id"

LitterboxMqtt = cg.esphome_ns.namespace("litterbox").class_(
    "LitterboxMqtt", cg.Component
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(LitterboxMqtt),
        cv.GenerateID(CONF_LITTERBOX_ID): cv.use_id(Litterbox),
        cv.GenerateID(CONF_MQTT_ID): cv.use_id(mqtt.MQTTClientComponent),
        # The box's own root.
        cv.Required(CONF_TOPIC): cv.publish_topic,
    }
).extend(cv.COMPONENT_SCHEMA)


def _final_validate(config):
    # Commands wait on the broker, which sends them again only to a new subscription.
    if fv.full_config.get()["mqtt"].get("persist_subscriptions"):
        raise cv.Invalid("litterbox_mqtt can't work with 'persist_subscriptions' under mqtt")
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    box = await cg.get_variable(config[CONF_LITTERBOX_ID])
    client = await cg.get_variable(config[CONF_MQTT_ID])
    var = cg.new_Pvariable(config[CONF_ID], box, client, config[CONF_TOPIC])
    cg.add(var.set_keepalive(CORE.config["mqtt"][CONF_KEEPALIVE]))
    await cg.register_component(var, config)
