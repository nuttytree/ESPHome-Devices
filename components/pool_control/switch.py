"""The pump switch and the service mode switch."""

import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG
from esphome.types import ConfigType

from . import CONF_POOL_CONTROL_ID, CONF_PUMP, CONF_PUMP_ID, PoolControl, Pump

DEPENDENCIES = ["pool_control"]

CONF_SERVICE_MODE = "service_mode"


def _validate(config: ConfigType) -> ConfigType:
    if CONF_PUMP in config and CONF_PUMP_ID not in config:
        raise cv.Invalid("pump_id is required for the pump switch", path=[CONF_PUMP])
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_POOL_CONTROL_ID): cv.use_id(PoolControl),
            cv.Optional(CONF_PUMP_ID): cv.use_id(Pump),
            # The pump decides when its relay closes, so these keep no state of their own
            cv.Optional(CONF_PUMP): switch.switch_schema(
                switch.ApplySwitch, block_inverted=True, icon="mdi:pump"
            ),
            cv.Optional(CONF_SERVICE_MODE): switch.switch_schema(
                switch.ApplySwitch,
                block_inverted=True,
                entity_category=ENTITY_CATEGORY_CONFIG,
                icon="mdi:wrench",
            ),
        }
    ),
    cv.has_at_least_one_key(CONF_PUMP, CONF_SERVICE_MODE),
    _validate,
)


async def to_code(config: ConfigType) -> None:
    if CONF_PUMP in config:
        pump = await cg.get_variable(config[CONF_PUMP_ID])
        switches = switch.sub_switches(config, parent=pump)
        # The switch follows the relay, which the pump publishes when it changes
        await switches(CONF_PUMP, pump.set_pump_switch, apply="command_manual(state)")
    if CONF_SERVICE_MODE in config:
        hub = await cg.get_variable(config[CONF_POOL_CONTROL_ID])
        switches = switch.sub_switches(config, parent=hub)
        await switches(
            CONF_SERVICE_MODE,
            hub.set_service_mode_switch,
            apply="command_service_mode(state)",
        )
