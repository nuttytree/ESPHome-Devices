"""A pump's runtime sensor, the sensors that only update while it circulates water, and
the estimated free chlorine sensor."""

import esphome.codegen as cg
from esphome.components import sensor
from esphome.components.const import CONF_TEMPERATURE_SENSOR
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
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_HOUR,
    UNIT_PARTS_PER_MILLION,
)
from esphome.core.entity_helpers import inherit_property_from
from esphome.types import ConfigType

from .. import CONF_PUMP_ID, CONF_SETTLE_TIME, Pump, pool_control_ns

DEPENDENCIES = ["pool_control"]

CONF_CIRCULATING = "circulating"
CONF_CYANURIC_ACID = "cyanuric_acid"
CONF_ESTIMATED_FREE_CHLORINE = "estimated_free_chlorine"
CONF_ORP_SENSOR = "orp_sensor"
CONF_PH_SENSOR = "ph_sensor"
CONF_REFERENCE_ORP = "reference_orp"
CONF_RUNTIME_TODAY = "runtime_today"
CONF_SLOPE = "slope"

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

FreeChlorineSensor = pool_control_ns.class_(
    "FreeChlorineSensor", sensor.Sensor, cg.Component
)

_MILLIVOLTS = cv.float_with_unit("ORP", "mV", optional_unit=True)

# An estimate for a person to read: see sensor/chlorine_core.cpp for the model. The ORP
# and slope limits only catch a value in the wrong unit or a slip of the finger.
ESTIMATED_FREE_CHLORINE_SCHEMA = (
    sensor.sensor_schema(
        FreeChlorineSensor,
        unit_of_measurement=UNIT_PARTS_PER_MILLION,
        accuracy_decimals=1,
        state_class=STATE_CLASS_MEASUREMENT,
        icon="mdi:beaker-question-outline",
    )
    .extend(
        {
            cv.Required(CONF_ORP_SENSOR): cv.use_id(sensor.Sensor),
            cv.Required(CONF_PH_SENSOR): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_TEMPERATURE_SENSOR): cv.use_id(sensor.Sensor),
            cv.Optional(CONF_CYANURIC_ACID, default="0ppm"): cv.All(
                cv.float_with_unit("cyanuric acid", "ppm", optional_unit=True),
                cv.float_range(min=0, max=300),
            ),
            cv.Optional(CONF_REFERENCE_ORP, default="700mV"): cv.All(
                _MILLIVOLTS, cv.float_range(min=300, max=1000)
            ),
            cv.Optional(CONF_SLOPE, default="80mV"): cv.All(
                _MILLIVOLTS, cv.float_range(min=20, max=200)
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


def _validate(config: ConfigType) -> ConfigType:
    # The estimate reads sensors, which are circulating sensors when the probes need
    # that. It has no pump of its own.
    for key in (CONF_RUNTIME_TODAY, CONF_CIRCULATING):
        if key in config and CONF_PUMP_ID not in config:
            raise cv.Invalid(f"pump_id is required for {key}", path=[key])
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Optional(CONF_PUMP_ID): cv.use_id(Pump),
            cv.Optional(CONF_RUNTIME_TODAY): sensor.sensor_schema(
                unit_of_measurement=UNIT_HOUR,
                accuracy_decimals=2,
                device_class=DEVICE_CLASS_DURATION,
                state_class=STATE_CLASS_TOTAL_INCREASING,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
                icon="mdi:timer-outline",
            ),
            cv.Optional(CONF_CIRCULATING): cv.ensure_list(CIRCULATING_SCHEMA),
            cv.Optional(CONF_ESTIMATED_FREE_CHLORINE): ESTIMATED_FREE_CHLORINE_SCHEMA,
        }
    ),
    cv.has_at_least_one_key(
        CONF_RUNTIME_TODAY, CONF_CIRCULATING, CONF_ESTIMATED_FREE_CHLORINE
    ),
    _validate,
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
    if CONF_PUMP_ID in config:
        pump = await cg.get_variable(config[CONF_PUMP_ID])
        sensors = sensor.sub_sensors(config)
        await sensors(CONF_RUNTIME_TODAY, pump.set_runtime_today_sensor)
        for conf in config.get(CONF_CIRCULATING, []):
            var = await sensor.new_sensor(conf)
            await cg.register_component(var, conf)
            cg.add(var.set_pump(pump))
            await cg.add_variable(var.set_source, conf[CONF_SOURCE_ID])
            cg.add(var.set_settle_time(conf[CONF_SETTLE_TIME].total_milliseconds))
    if conf := config.get(CONF_ESTIMATED_FREE_CHLORINE):
        var = await sensor.new_sensor(conf)
        await cg.register_component(var, conf)
        await cg.add_variable(var.set_orp_sensor, conf[CONF_ORP_SENSOR])
        await cg.add_variable(var.set_ph_sensor, conf[CONF_PH_SENSOR])
        if temperature := conf.get(CONF_TEMPERATURE_SENSOR):
            await cg.add_variable(var.set_temperature_sensor, temperature)
        cg.add(var.set_cyanuric_acid(conf[CONF_CYANURIC_ACID]))
        cg.add(var.set_reference_orp(conf[CONF_REFERENCE_ORP]))
        cg.add(var.set_slope(conf[CONF_SLOPE]))
