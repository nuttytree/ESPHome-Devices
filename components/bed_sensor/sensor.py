import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import CONF_COUNT, ENTITY_CATEGORY_DIAGNOSTIC
from esphome.types import ConfigType

from . import BED_SENSOR_CHILD_SCHEMA, CONF_BED_SENSOR_ID

DEPENDENCIES = ["bed_sensor"]

CONF_SIDE_ONE_VALUE = "side_one_value"
CONF_SIDE_TWO_VALUE = "side_two_value"

ICON_COUNTER = "mdi:counter"
ICON_NUMERIC = "mdi:numeric"

VALUE_SCHEMA = sensor.sensor_schema(
    icon=ICON_NUMERIC,
    accuracy_decimals=0,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
)

CONFIG_SCHEMA = BED_SENSOR_CHILD_SCHEMA.extend(
    {
        cv.Optional(CONF_SIDE_ONE_VALUE): VALUE_SCHEMA,
        cv.Optional(CONF_SIDE_TWO_VALUE): VALUE_SCHEMA,
        cv.Optional(CONF_COUNT): sensor.sensor_schema(
            icon=ICON_COUNTER,
            accuracy_decimals=0,
        ),
    }
)


async def to_code(config: ConfigType) -> None:
    hub = await cg.get_variable(config[CONF_BED_SENSOR_ID])
    sensors = sensor.sub_sensors(config)
    await sensors(CONF_SIDE_ONE_VALUE, hub.set_side_one_value_sensor)
    await sensors(CONF_SIDE_TWO_VALUE, hub.set_side_two_value_sensor)
    await sensors(CONF_COUNT, hub.set_count_sensor)
