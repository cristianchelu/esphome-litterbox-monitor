"""Sends the litter box's visit records to an MQTT broker.

The start of the MQTT side. State, commands, cats added at run time and Home
Assistant discovery belong here too: docs/MQTT.md has the proposed topics.
"""

import esphome.codegen as cg
from esphome.components import mqtt
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_MQTT_ID, CONF_TOPIC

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
        # The box's own root. Records go to <topic>/visit/last.
        cv.Required(CONF_TOPIC): cv.publish_topic,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    box = await cg.get_variable(config[CONF_LITTERBOX_ID])
    client = await cg.get_variable(config[CONF_MQTT_ID])
    var = cg.new_Pvariable(config[CONF_ID], box, client, config[CONF_TOPIC])
    await cg.register_component(var, config)
