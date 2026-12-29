"""The fault reset button of a pump or heater and the stop all button."""

import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG
from esphome.types import ConfigType

from . import (
    CONF_HEATER_ID,
    CONF_POOL_CONTROL_ID,
    CONF_PUMP_ID,
    Heater,
    PoolControl,
    Pump,
)

DEPENDENCIES = ["pool_control"]

CONF_RESET_FAULT = "reset_fault"
CONF_STOP_ALL = "stop_all"


def _validate(config: ConfigType) -> ConfigType:
    if (
        CONF_RESET_FAULT in config
        and CONF_PUMP_ID not in config
        and CONF_HEATER_ID not in config
    ):
        raise cv.Invalid(
            "pump_id or heater_id is required for the fault reset button",
            path=[CONF_RESET_FAULT],
        )
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_POOL_CONTROL_ID): cv.use_id(PoolControl),
            cv.Optional(CONF_PUMP_ID): cv.use_id(Pump),
            cv.Optional(CONF_HEATER_ID): cv.use_id(Heater),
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
    cv.has_at_most_one_key(CONF_PUMP_ID, CONF_HEATER_ID),
    _validate,
)


async def to_code(config: ConfigType) -> None:
    if CONF_RESET_FAULT in config:
        equipment = await cg.get_variable(
            config.get(CONF_PUMP_ID) or config[CONF_HEATER_ID]
        )
        buttons = button.sub_buttons(config, parent=equipment)
        await buttons(CONF_RESET_FAULT, None, apply="command_reset_fault()")
    if CONF_STOP_ALL in config:
        hub = await cg.get_variable(config[CONF_POOL_CONTROL_ID])
        buttons = button.sub_buttons(config, parent=hub)
        await buttons(CONF_STOP_ALL, None, apply="command_stop_all()")
