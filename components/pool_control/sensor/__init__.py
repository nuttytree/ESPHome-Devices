"""A pump's runtime sensor and the sensors that only update while it circulates water."""

import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_ACCURACY_DECIMALS,
    CONF_DEVICE_CLASS,
    CONF_ICON,
    CONF_SOURCE_ID,
    CONF_STATE_CLASS,
    CONF_UNIT_OF_MEASUREMENT,
    DEVICE_CLASS_DURATION,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_HOUR,
)
from esphome.core.entity_helpers import inherit_property_from
from esphome.types import ConfigType

from .. import CONF_PUMP_ID, CONF_SETTLE_TIME, Pump, pool_control_ns

DEPENDENCIES = ["pool_control"]

CONF_CIRCULATING = "circulating"
CONF_RUNTIME_TODAY = "runtime_today"

CirculatingSensor = pool_control_ns.class_(
    "CirculatingSensor", sensor.Sensor, cg.Component
)

CIRCULATING_SCHEMA = (
    sensor.sensor_schema(CirculatingSensor)
    .extend(
        {
            cv.Required(CONF_SOURCE_ID): cv.use_id(sensor.Sensor),
            cv.Optional(
                CONF_SETTLE_TIME, default="60s"
            ): cv.positive_time_period_milliseconds,
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Required(CONF_PUMP_ID): cv.use_id(Pump),
            cv.Optional(CONF_RUNTIME_TODAY): sensor.sensor_schema(
                unit_of_measurement=UNIT_HOUR,
                accuracy_decimals=2,
                device_class=DEVICE_CLASS_DURATION,
                state_class=STATE_CLASS_TOTAL_INCREASING,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
                icon="mdi:timer-outline",
            ),
            cv.Optional(CONF_CIRCULATING): cv.ensure_list(CIRCULATING_SCHEMA),
        }
    ),
    cv.has_at_least_one_key(CONF_RUNTIME_TODAY, CONF_CIRCULATING),
)

# A circulating sensor stands in for its source, so it looks like it unless told otherwise
_INHERIT_FROM_SOURCE = cv.All(
    *(
        inherit_property_from(key, CONF_SOURCE_ID)
        for key in (
            CONF_UNIT_OF_MEASUREMENT,
            CONF_ICON,
            CONF_ACCURACY_DECIMALS,
            CONF_DEVICE_CLASS,
            CONF_STATE_CLASS,
        )
    )
)


def _final_validate(config: ConfigType) -> ConfigType:
    for conf in config.get(CONF_CIRCULATING, []):
        _INHERIT_FROM_SOURCE(conf)
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config: ConfigType) -> None:
    pump = await cg.get_variable(config[CONF_PUMP_ID])
    sensors = sensor.sub_sensors(config)
    await sensors(CONF_RUNTIME_TODAY, pump.set_runtime_today_sensor)
    for conf in config.get(CONF_CIRCULATING, []):
        var = await sensor.new_sensor(conf)
        await cg.register_component(var, conf)
        cg.add(var.set_pump(pump))
        await cg.add_variable(var.set_source, conf[CONF_SOURCE_ID])
        cg.add(var.set_settle_time(conf[CONF_SETTLE_TIME].total_milliseconds))
