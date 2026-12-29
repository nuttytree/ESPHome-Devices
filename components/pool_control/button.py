"""The fault reset button of a pump and the stop all button."""

import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG
from esphome.types import ConfigType

from . import CONF_POOL_CONTROL_ID, CONF_PUMP_ID, PoolControl, Pump

DEPENDENCIES = ["pool_control"]

CONF_RESET_FAULT = "reset_fault"
CONF_STOP_ALL = "stop_all"


def _validate(config: ConfigType) -> ConfigType:
    if CONF_RESET_FAULT in config and CONF_PUMP_ID not in config:
        raise cv.Invalid(
            "pump_id is required for the fault reset button", path=[CONF_RESET_FAULT]
        )
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_POOL_CONTROL_ID): cv.use_id(PoolControl),
            cv.Optional(CONF_PUMP_ID): cv.use_id(Pump),
            cv.Optional(CONF_RESET_FAULT): button.button_schema(
                button.ApplyButton,
                entity_category=ENTITY_CATEGORY_CONFIG,
                icon="mdi:restart-alert",
            ),
            cv.Optional(CONF_STOP_ALL): button.button_schema(
                button.ApplyButton, icon="mdi:stop-circle-outline"
            ),
        }
    ),
    cv.has_at_least_one_key(CONF_RESET_FAULT, CONF_STOP_ALL),
    _validate,
)


async def to_code(config: ConfigType) -> None:
    if CONF_RESET_FAULT in config:
        pump = await cg.get_variable(config[CONF_PUMP_ID])
        buttons = button.sub_buttons(config, parent=pump)
        await buttons(CONF_RESET_FAULT, None, apply="command_reset_fault()")
    if CONF_STOP_ALL in config:
        hub = await cg.get_variable(config[CONF_POOL_CONTROL_ID])
        buttons = button.sub_buttons(config, parent=hub)
        await buttons(CONF_STOP_ALL, None, apply="command_stop_all()")
