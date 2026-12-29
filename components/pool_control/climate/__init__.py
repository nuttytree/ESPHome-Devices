"""The thermostat of a heater."""

import esphome.codegen as cg
from esphome.components import climate
import esphome.config_validation as cv
from esphome.types import ConfigType

from .. import CONF_HEATER_ID, Heater, pool_control_ns

DEPENDENCIES = ["pool_control"]

CONF_DEFAULT_TARGET_TEMPERATURE = "default_target_temperature"

PoolControlClimate = pool_control_ns.class_(
    "PoolControlClimate", climate.Climate, cg.Component
)

CONFIG_SCHEMA = (
    climate.climate_schema(PoolControlClimate)
    .extend(
        {
            cv.Required(CONF_HEATER_ID): cv.use_id(Heater),
            # Used until a target has been set and saved
            cv.Optional(
                CONF_DEFAULT_TARGET_TEMPERATURE, default="80°F"
            ): cv.temperature,
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config: ConfigType) -> None:
    var = await climate.new_climate(config)
    await cg.register_component(var, config)
    await cg.register_parented(var, config[CONF_HEATER_ID])
    cg.add(var.set_default_target_temperature(config[CONF_DEFAULT_TARGET_TEMPERATURE]))
