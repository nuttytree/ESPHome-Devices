import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_STATUS
from esphome.types import ConfigType

from . import BED_SENSOR_CHILD_SCHEMA, CONF_BED_SENSOR_ID, ICON_BED

DEPENDENCIES = ["bed_sensor"]

CONFIG_SCHEMA = BED_SENSOR_CHILD_SCHEMA.extend(
    {
        cv.Optional(CONF_STATUS): text_sensor.text_sensor_schema(icon=ICON_BED),
    }
)


async def to_code(config: ConfigType) -> None:
    hub = await cg.get_variable(config[CONF_BED_SENSOR_ID])
    sensors = text_sensor.sub_text_sensors(config)
    await sensors(CONF_STATUS, hub.set_status_text_sensor)
