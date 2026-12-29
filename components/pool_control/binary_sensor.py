"""The running and problem binary sensors of a pump or heater."""

import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_PROBLEM,
    DEVICE_CLASS_RUNNING,
    ENTITY_CATEGORY_DIAGNOSTIC,
)
from esphome.types import ConfigType

from . import CONF_HEATER_ID, CONF_PUMP_ID, Heater, Pump

DEPENDENCIES = ["pool_control"]

CONF_PROBLEM = "problem"
CONF_RUNNING = "running"


def _validate(config: ConfigType) -> ConfigType:
    if CONF_RUNNING in config and CONF_PUMP_ID not in config:
        raise cv.Invalid("Only a pump has a running sensor", path=[CONF_RUNNING])
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Optional(CONF_PUMP_ID): cv.use_id(Pump),
            cv.Optional(CONF_HEATER_ID): cv.use_id(Heater),
            cv.Optional(CONF_RUNNING): binary_sensor.binary_sensor_schema(
                device_class=DEVICE_CLASS_RUNNING,
            ),
            cv.Optional(CONF_PROBLEM): binary_sensor.binary_sensor_schema(
                device_class=DEVICE_CLASS_PROBLEM,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
        }
    ),
    cv.has_exactly_one_key(CONF_PUMP_ID, CONF_HEATER_ID),
    cv.has_at_least_one_key(CONF_RUNNING, CONF_PROBLEM),
    _validate,
)


async def to_code(config: ConfigType) -> None:
    equipment = await cg.get_variable(
        config.get(CONF_PUMP_ID) or config[CONF_HEATER_ID]
    )
    sensors = binary_sensor.sub_binary_sensors(config)
    await sensors(CONF_RUNNING, equipment.set_running_binary_sensor)
    await sensors(CONF_PROBLEM, equipment.set_problem_binary_sensor)
