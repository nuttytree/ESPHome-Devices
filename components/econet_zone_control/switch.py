import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv
from esphome.types import ConfigType

from .climate import CONF_ECONET_ZONE_CONTROL_ID, EcoNetZoneControl

CONFIG_SCHEMA = switch.switch_schema(
    switch.ApplySwitch,
    default_restore_mode="RESTORE_DEFAULT_ON",
    icon="mdi:fan",
).extend(
    {
        cv.GenerateID(CONF_ECONET_ZONE_CONTROL_ID): cv.use_id(EcoNetZoneControl),
    }
)


async def to_code(config: ConfigType) -> None:
    hub = await cg.get_variable(config[CONF_ECONET_ZONE_CONTROL_ID])
    await switch.sub_switches(config, parent=hub).create(
        config,
        hub.set_idle_fan_control_switch,
        apply="set_idle_fan_control(state)",
        publish="before",
    )
