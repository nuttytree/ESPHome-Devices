"""The status text sensor of a pump or heater: the one reason it is in its current state."""

import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_STATUS, ENTITY_CATEGORY_DIAGNOSTIC
from esphome.types import ConfigType

from . import CONF_HEATER_ID, CONF_PUMP_ID, Heater, Pump

DEPENDENCIES = ["pool_control"]

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Optional(CONF_PUMP_ID): cv.use_id(Pump),
            cv.Optional(CONF_HEATER_ID): cv.use_id(Heater),
            cv.Required(CONF_STATUS): text_sensor.text_sensor_schema(
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
                icon="mdi:information-outline",
            ),
        }
    ),
    cv.has_exactly_one_key(CONF_PUMP_ID, CONF_HEATER_ID),
)


async def to_code(config: ConfigType) -> None:
    equipment = await cg.get_variable(
        config.get(CONF_PUMP_ID) or config[CONF_HEATER_ID]
    )
    sensors = text_sensor.sub_text_sensors(config)
    await sensors(CONF_STATUS, equipment.set_status_text_sensor)
