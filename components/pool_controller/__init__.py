import esphome.codegen as cg
from esphome.components import binary_sensor, time
from esphome.components.const import CONF_STATE_SAVE_INTERVAL
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_NAME, CONF_TIME_ID
from esphome.types import ConfigType

from .const import (
    CONF_AUXILIARY_PUMPS,
    CONF_DISABLE_PUMPS_SENSOR,
    CONF_MAX_RESUME_AGE,
    CONF_PRIMARY_PUMP,
    CONF_SEQUENCE_DELAY,
)
from .schema.heater import CONF_POOL_HEATER, POOL_HEATER_SCHEMA, heater_to_code
from .schema.pump import (
    AUX_PUMP_SCHEMA,
    PRIMARY_PUMP_SCHEMA,
    pump_to_code,
    schedule_select_to_code,
)
from .schema.types import PoolController

AUTO_LOAD = [
    "binary_sensor",
    "button",
    "select",
    "switch",
    "text_sensor",
    "water_heater",
]
CODEOWNERS = ["@nuttytree"]
DEPENDENCIES = ["time"]
DOMAIN = "pool_controller"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(PoolController),
        cv.GenerateID(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
        cv.Required(CONF_PRIMARY_PUMP): PRIMARY_PUMP_SCHEMA,
        cv.Optional(CONF_AUXILIARY_PUMPS, default=[]): cv.ensure_list(AUX_PUMP_SCHEMA),
        cv.Optional(
            CONF_SEQUENCE_DELAY, default="2s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_DISABLE_PUMPS_SENSOR): cv.use_id(binary_sensor.BinarySensor),
        cv.Optional(
            CONF_STATE_SAVE_INTERVAL, default="5min"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_MAX_RESUME_AGE, default="10min"): cv.All(
            cv.positive_time_period_seconds,
            cv.Range(min=cv.TimePeriod(seconds=1)),
        ),
        cv.Optional(CONF_POOL_HEATER): POOL_HEATER_SCHEMA,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    rtc = await cg.add_variable(var.set_rtc, config[CONF_TIME_ID])

    delay_ms = config[CONF_SEQUENCE_DELAY]
    cg.add(var.set_sequence_delay(delay_ms))
    cg.add(var.set_state_save_interval(config[CONF_STATE_SAVE_INTERVAL]))
    cg.add(var.set_max_resume_age(config[CONF_MAX_RESUME_AGE]))

    disable_sensor = await cg.add_variable(
        var.set_disable_pumps_sensor, config.get(CONF_DISABLE_PUMPS_SENSOR)
    )

    # Primary pump
    primary_config = config[CONF_PRIMARY_PUMP]
    primary = cg.new_Pvariable(primary_config[CONF_ID])
    await pump_to_code(primary, primary_config, delay_ms, disable_sensor, rtc)
    cg.add(var.set_primary_pump(primary))
    await schedule_select_to_code(primary, primary_config, "Always")

    # Auxiliary pumps
    primary_name = primary_config.get(CONF_NAME, "Primary Pump")
    aux_pumps = []
    for aux_config in config.get(CONF_AUXILIARY_PUMPS, []):
        aux = cg.new_Pvariable(aux_config[CONF_ID])
        await pump_to_code(aux, aux_config, delay_ms, disable_sensor, rtc)
        cg.add(aux.set_primary_pump(primary))
        await schedule_select_to_code(
            aux, aux_config, f"When {primary_name} is Running"
        )
        aux_pumps.append(aux)

    if aux_pumps:
        cg.add(var.set_auxiliary_pumps(aux_pumps))

    # Pool heater (optional)
    if (heater_config := config.get(CONF_POOL_HEATER)) is not None:
        await heater_to_code(var, heater_config, primary)
