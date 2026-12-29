"""The mode and schedule selects of a pump."""

import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv
from esphome.const import CONF_MODE, ENTITY_CATEGORY_CONFIG
from esphome.types import ConfigType

from . import CONF_PUMP_ID, PUMP_MODE_OPTIONS, Pump, pump_schedule_names

DEPENDENCIES = ["pool_control"]

CONF_SCHEDULE = "schedule"

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Required(CONF_PUMP_ID): cv.use_id(Pump),
            cv.Optional(CONF_MODE): select.select_schema(
                select.ApplySelect, icon="mdi:pump"
            ),
            cv.Optional(CONF_SCHEDULE): select.select_schema(
                select.ApplySelect,
                entity_category=ENTITY_CATEGORY_CONFIG,
                icon="mdi:calendar-clock",
            ),
        }
    ),
    cv.has_at_least_one_key(CONF_MODE, CONF_SCHEDULE),
)


def _final_validate(config: ConfigType) -> ConfigType:
    if CONF_SCHEDULE in config and not pump_schedule_names(config[CONF_PUMP_ID]):
        raise cv.Invalid(
            f"Pump '{config[CONF_PUMP_ID].id}' has no schedules to select from",
            path=[CONF_SCHEDULE],
        )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config: ConfigType) -> None:
    pump = await cg.get_variable(config[CONF_PUMP_ID])
    selects = select.sub_selects(config, parent=pump)
    # The pump publishes the option itself, also when an action changes it
    await selects(
        CONF_MODE,
        pump.set_mode_select,
        apply="command_mode_index(index)",
        options=PUMP_MODE_OPTIONS,
    )
    await selects(
        CONF_SCHEDULE,
        pump.set_schedule_select,
        apply="command_schedule(index)",
        options=pump_schedule_names(config[CONF_PUMP_ID]),
    )
