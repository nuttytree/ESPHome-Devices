import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_OCCUPANCY
from esphome.types import ConfigType

from . import (
    BED_SENSOR_CHILD_SCHEMA,
    CONF_BED_SENSOR_ID,
    CONF_SIDE_ONE,
    CONF_SIDE_TWO,
    ICON_BED,
)

DEPENDENCIES = ["bed_sensor"]

CONF_SOMEONE = "someone"

OCCUPANCY_SCHEMA = binary_sensor.binary_sensor_schema(
    device_class=DEVICE_CLASS_OCCUPANCY,
    icon=ICON_BED,
)

CONFIG_SCHEMA = BED_SENSOR_CHILD_SCHEMA.extend(
    {
        cv.Optional(CONF_SIDE_ONE): OCCUPANCY_SCHEMA,
        cv.Optional(CONF_SIDE_TWO): OCCUPANCY_SCHEMA,
        cv.Optional(CONF_SOMEONE): OCCUPANCY_SCHEMA,
    }
)


async def to_code(config: ConfigType) -> None:
    hub = await cg.get_variable(config[CONF_BED_SENSOR_ID])
    sensors = binary_sensor.sub_binary_sensors(config)
    await sensors(CONF_SIDE_ONE, hub.set_side_one_binary_sensor)
    await sensors(CONF_SIDE_TWO, hub.set_side_two_binary_sensor)
    await sensors(CONF_SOMEONE, hub.set_someone_binary_sensor)
